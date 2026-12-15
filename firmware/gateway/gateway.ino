// surface_node_s3.ino — ESP32-S3 (Board: ESP32S3 Dev Module, USB CDC On Boot: Enabled)
// Receives ESP-NOW from the band (type 2) and the pit node (type 1),
// connects to a Wi-Fi hotspot, and writes to Firebase in the dashboard's format:
//   /workers/<BAND_ID>  and  /nodes/<NODE_ID>  and  /incidents (on status change)
//
// DEMO MODE: button on GPIO 4 (to GND) or serial key 't' toggles "worker in tunnel".
// Depth sent to Firebase = real band depth + demo depth (ramps to DEMO_DEPTH_M).
//
// Firebase Realtime Database rules must allow writes without login (test mode):
//   { "rules": { ".read": true, ".write": true } }

#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <math.h>
#include <Firebase_ESP_Client.h>
#include "addons/TokenHelper.h"
#include "addons/RTDBHelper.h"

// ---------- credentials ----------
#define WIFI_SSID     ""
#define WIFI_PASSWORD ""
#define API_KEY       "AIzaSyDHsF6a0AkB3t57Ai-UWMyiLbpj0XM43Tk"
#define DATABASE_URL  "gem-pit-safety-ce001-default-rtdb.asia-southeast1.firebasedatabase.app"

// ---------- which records in the database this hardware updates ----------
#define BAND_ID "B-01"     // must exist under /workers
#define NODE_ID "N-01"     // must exist under /nodes

// ---------- test mode ----------
#define SIMULATE false     // true = fake data (no sensors needed)

// ---------- demo: worker walks into the tunnel ----------
#define DEMO_BUTTON_PIN     4      // button between GPIO 4 and GND
#define DEMO_DEPTH_M        4.0    // how deep the worker appears in the tunnel
#define DEMO_RAMP_M_PER_S   0.5    // walking speed into / out of the tunnel

// ---------- pins ----------
#define PIN_LED_GREEN  16
#define PIN_LED_YELLOW 17
#define PIN_LED_RED    18
#define PIN_BUZZER     15

// ---------- timing ----------
#define LINK_TIMEOUT_MS    10000
#define STATUS_EVERY_MS    1000
#define FIREBASE_EVERY_MS  2000
#define WIFI_CONNECT_TIMEOUT_MS 30000

// ---------- packet structs — MUST match band_c3.ino and pit_node.ino byte-for-byte ----------
typedef struct __attribute__((packed)) {
  uint8_t type;          // 1 = gas
  uint8_t level;         // 0 OK, 1 RISING, 2 FAULT, 3 WARNING, 4 DANGER, 255 WARMUP
  float   idx[4];        // MQ135, MQ4, MQ7, MQ2
  float   temp, hum;
} GasPacket;             // 26 bytes

typedef struct __attribute__((packed)) {
  uint8_t type;          // 2 = band
  uint8_t state;         // 0 ACTIVE, 1 COUNTDOWN, 2 MAN DOWN
  uint8_t sos, heat, tooDeep;
  float   depth, temp;
} BandPacket;            // 13 bytes

// ---------- state ----------
GasPacket  gas  = {};
BandPacket band = {};
volatile bool haveGas  = false, haveBand  = false;
volatile unsigned long lastGas  = 0, lastBand  = 0;
volatile unsigned long gasCount = 0, bandCount = 0;
unsigned long lastStatus   = 0;
unsigned long lastFirebase = 0;

// ---------- demo state ----------
bool  demoInTunnel = false;
float demoDepth    = 0;
unsigned long lastDemoUpdate = 0;

// ---------- Firebase ----------
FirebaseData   fbdo;
FirebaseAuth   auth;
FirebaseConfig config;
bool firebaseReady = false;

// ---------- receive handler ----------
void handlePacket(const uint8_t *data, int len) {
  if (len < 1) return;
  uint8_t type = data[0];

  if (type == 1 && len == (int)sizeof(GasPacket)) {
    memcpy(&gas, data, sizeof(gas));
    lastGas = millis();
    gasCount++;
    haveGas = true;
  } else if (type == 2 && len == (int)sizeof(BandPacket)) {
    memcpy(&band, data, sizeof(band));
    lastBand = millis();
    bandCount++;
    haveBand = true;
  }
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  (void)info;
  handlePacket(data, len);
}
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
  (void)mac;
  handlePacket(data, len);
}
#endif

// ---------- LED / buzzer ----------
void setLEDs(bool red, bool yellow) {
  digitalWrite(PIN_LED_RED,    red ? HIGH : LOW);
  digitalWrite(PIN_LED_YELLOW, (yellow && !red) ? HIGH : LOW);
  digitalWrite(PIN_LED_GREEN,  (!red && !yellow) ? HIGH : LOW);
}

// quiet = true while the pit node is warming up (no beeping for 5 minutes)
void updateBuzzer(unsigned long now, bool red, bool yellow, bool quiet) {
  bool on = false;
  if (red)                    on = (now / 150) % 2;
  else if (yellow && !quiet)  on = (now % 2000) < 150;
  digitalWrite(PIN_BUZZER, on ? HIGH : LOW);
}

// ---------- helpers ----------
float safe(float v) { return (isnan(v) || isinf(v)) ? 0.0f : v; }

// UTC seconds, or 0 if the clock is not set yet
unsigned long nowSec() {
  time_t t = time(nullptr);
  return (t > 1700000000) ? (unsigned long)t : 0;
}

// UTC seconds of the last packet (now minus its age)
unsigned long seenSec(unsigned long lastMs) {
  unsigned long n = nowSec();
  if (n == 0 || lastMs == 0) return 0;
  return n - (millis() - lastMs) / 1000;
}

// Depth shown on the dashboard = real band depth + demo depth
float shownDepth() {
  return safe(band.depth) + demoDepth;
}

// ---------- demo: walk into / out of the tunnel ----------
void toggleDemo() {
  demoInTunnel = !demoInTunnel;
  Serial.printf(">>> DEMO: worker %s the tunnel (target %.1f m)\n",
                demoInTunnel ? "ENTERING" : "LEAVING",
                demoInTunnel ? (float)DEMO_DEPTH_M : 0.0f);
}

void updateDemo(unsigned long now) {
  // button (active LOW) with simple debounce
  static bool lastBtn = HIGH;
  static unsigned long lastPress = 0;
  bool btn = digitalRead(DEMO_BUTTON_PIN);
  if (btn == LOW && lastBtn == HIGH && now - lastPress > 300) {
    lastPress = now;
    toggleDemo();
  }
  lastBtn = btn;

  // serial key 't'
  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == 't' || ch == 'T') toggleDemo();
  }

  // smooth ramp toward the target depth
  float dt = (now - lastDemoUpdate) / 1000.0f;
  lastDemoUpdate = now;
  float target = demoInTunnel ? (float)DEMO_DEPTH_M : 0.0f;
  float step = DEMO_RAMP_M_PER_S * dt;
  if (demoDepth < target)      demoDepth = min(demoDepth + step, target);
  else if (demoDepth > target) demoDepth = max(demoDepth - step, target);
}

// Band status in the dashboard's words
const char* bandStatus(bool lost, const char*& reason) {
  if (lost)           { reason = "SIGNAL LOST";  return "LOST"; }
  if (band.sos)       { reason = "SOS";          return "DANGER"; }
  if (band.state == 2){ reason = "MAN DOWN";     return "DANGER"; }
  if (band.state == 1){ reason = "NO MOVEMENT";  return "WARNING"; }
  if (band.tooDeep)   { reason = "TOO DEEP";     return "WARNING"; }
  if (band.heat)      { reason = "HEAT";         return "WARNING"; }
  reason = "";
  return "OK";
}

// Gas level in the dashboard's words
const char* gasLevelName(bool lost) {
  if (lost)            return "WARNING";
  if (gas.level == 255) return "WARMUP";   // warm-up is NOT a real gas warning
  if (gas.level == 0)   return "OK";
  if (gas.level == 4)   return "DANGER";
  return "WARNING";                        // 1 rising, 2 fault, 3 warning
}

// One row in /incidents when a status changes
void logIncident(const char* who, const char* status, const char* reason, float depth) {
  FirebaseJson j;
  j.set("workerId", who);
  j.set("status", status);
  j.set("reason", reason);
  j.set("time", (int)nowSec());
  j.set("depth", safe(depth));
  if (!Firebase.RTDB.pushJSON(&fbdo, "/incidents", &j)) {
    Serial.printf("[Firebase] incident FAIL: %s\n", fbdo.errorReason().c_str());
  }
}

// ---------- Firebase push ----------
void pushFirebase(unsigned long now) {
  if (!firebaseReady) return;
  if (WiFi.status() != WL_CONNECTED || !Firebase.ready()) {
    Serial.println("[Firebase] not ready");
    return;
  }

  bool gasLost  = !haveGas  || (now - lastGas  > LINK_TIMEOUT_MS);
  bool bandLost = !haveBand || (now - lastBand > LINK_TIMEOUT_MS);

  // ----- worker band  ->  /workers/<BAND_ID> -----
  const char* reason = "";
  const char* st = bandStatus(bandLost, reason);

  FirebaseJson w;
  w.set("status", st);
  w.set("reason", reason);
  if (haveBand) {
    w.set("depth", shownDepth());          // real depth + demo depth
    w.set("temp",  safe(band.temp));
    unsigned long s = seenSec(lastBand);
    if (s) w.set("lastSeen", (int)s);      // epoch seconds
  }
  if (!Firebase.RTDB.updateNode(&fbdo, "/workers/" BAND_ID, &w)) {
    Serial.printf("[Firebase] workers FAIL code=%d %s\n", fbdo.httpCode(), fbdo.errorReason().c_str());
  }

  static String lastBandStatus = "";
  String nowBand = String(st) + reason;
  if (lastBandStatus.length() && nowBand != lastBandStatus) {
    logIncident(BAND_ID, st, st[0] == 'O' ? "Back to normal" : reason, shownDepth());
  }
  lastBandStatus = nowBand;

  // ----- pit node  ->  /nodes/<NODE_ID> -----
  const char* lvl = gasLevelName(gasLost);

  FirebaseJson n;
  n.set("level", lvl);
  if (haveGas) {
    n.set("gas/co",    safe(gas.idx[2]));   // MQ7
    n.set("gas/co2",   safe(gas.idx[0]));   // MQ135
    n.set("gas/ch4",   safe(gas.idx[1]));   // MQ4
    n.set("gas/smoke", safe(gas.idx[3]));   // MQ2
    n.set("temp", safe(gas.temp));
    n.set("hum",  safe(gas.hum));
    unsigned long s = seenSec(lastGas);
    if (s) n.set("lastSeen", (int)s);      // epoch seconds
  }
  if (!Firebase.RTDB.updateNode(&fbdo, "/nodes/" NODE_ID, &n)) {
    Serial.printf("[Firebase] nodes FAIL code=%d %s\n", fbdo.httpCode(), fbdo.errorReason().c_str());
  }

  static String lastNodeLevel = "";
  if (lastNodeLevel.length() && lastNodeLevel != lvl) {
    logIncident(NODE_ID, lvl, strcmp(lvl, "OK") == 0 ? "Back to normal" : "Gas level changed", 0);
  }
  lastNodeLevel = lvl;

  static int dbgCnt = 0;
  if (++dbgCnt % 5 == 0) {
    Serial.printf("[Firebase] nowSec=%lu gasSeen=%lu bandSeen=%lu\n",
                  nowSec(), seenSec(lastGas), seenSec(lastBand));
  }

  Serial.printf("[Firebase] pushed  %s=%s (depth %.1f m)  %s=%s\n",
                BAND_ID, st, shownDepth(), NODE_ID, lvl);
}

// ---------- fake data for testing without sensors ----------
void simulateData(unsigned long now) {
  static unsigned long lastSim = 0;
  if (now - lastSim < 1000) return;
  lastSim = now;
  float t = now / 1000.0;

  gas.type  = 1;
  gas.level = (now / 10000) % 5;
  gas.idx[0] = 1.0 + 0.5 * sin(t / 5.0);
  gas.idx[1] = 1.0 + 0.5 * sin(t / 6.0);
  gas.idx[2] = 1.0 + 0.5 * sin(t / 7.0);
  gas.idx[3] = 1.0 + 0.5 * sin(t / 8.0);
  gas.temp   = 28 + 2 * sin(t / 20.0);
  gas.hum    = 60 + 5 * cos(t / 15.0);
  lastGas = now; gasCount++; haveGas = true;

  band.type    = 2;
  band.state   = 0;
  band.sos     = 0;
  band.heat    = (now / 15000) % 2;
  band.tooDeep = 0;
  band.depth   = 5 + 3 * sin(t / 10.0);
  band.temp    = 30;
  lastBand = now; bandCount++; haveBand = true;
}

// ---------- setup ----------
void setup() {
  Serial.begin(115200);
  delay(1500);
  Serial.println();
  Serial.println("=== Surface node (gateway) ===");
  if (SIMULATE) Serial.println("*** SIMULATION MODE: fake data ***");

  pinMode(PIN_LED_GREEN,  OUTPUT);
  pinMode(PIN_LED_YELLOW, OUTPUT);
  pinMode(PIN_LED_RED,    OUTPUT);
  pinMode(PIN_BUZZER,     OUTPUT);
  pinMode(DEMO_BUTTON_PIN, INPUT_PULLUP);
  setLEDs(false, false);
  digitalWrite(PIN_BUZZER, LOW);
  lastDemoUpdate = millis();
  Serial.printf("Demo: press button on GPIO %d (or type 't') to send the worker into the tunnel (%.1f m)\n",
                DEMO_BUTTON_PIN, (float)DEMO_DEPTH_M);

  // ---- 1) Wi-Fi FIRST — sets the radio channel to the hotspot's channel ----
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("WiFi connecting");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED) {
    delay(300);
    Serial.print(".");
    if (millis() - t0 > WIFI_CONNECT_TIMEOUT_MS) {
      Serial.println("\nWiFi connect TIMEOUT — continuing without Wi-Fi");
      break;
    }
  }

  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("\nWiFi connected. Channel = %d\n", WiFi.channel());
    Serial.printf("IP = %s\n", WiFi.localIP().toString().c_str());
    Serial.printf("Surface MAC: %s\n", WiFi.macAddress().c_str());
    esp_wifi_set_channel(WiFi.channel(), WIFI_SECOND_CHAN_NONE);
    Serial.printf("ESP-NOW channel forced to %d\n", WiFi.channel());
  } else {
    Serial.println("WiFi NOT connected — ESP-NOW stays on channel 1");
  }

  // ---- 2) ESP-NOW init AFTER the channel has been forced ----
  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
  } else {
    esp_now_register_recv_cb(onRecv);
    Serial.printf("ESP-NOW ready, listening on channel %d...\n", WiFi.channel());
  }

  // ---- 3) NTP time (needed for Firebase TLS and for lastSeen) ----
  configTime(0, 0, "pool.ntp.org", "time.google.com");
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("Waiting for NTP");
    time_t nowT = time(nullptr);
    int tries = 0;
    while (nowT < 1700000000 && tries < 100) {   // 30 s
      delay(300);
      Serial.print(".");
      nowT = time(nullptr);
      tries++;
    }
    Serial.println(nowT >= 1700000000 ? " OK" : " FAILED (clock not set)");
    Serial.printf("NTP epoch = %lu\n", (unsigned long)nowT);
  }

  // ---- 4) Firebase ----
  if (WiFi.status() == WL_CONNECTED) {
    config.api_key      = API_KEY;
    config.database_url = DATABASE_URL;
    config.signer.test_mode = true;   // open rules, no login

    Firebase.begin(&config, &auth);
    Firebase.reconnectWiFi(true);
    firebaseReady = true;
    Serial.println("Firebase ready (test mode — no auth)");
  } else {
    Serial.println("Firebase skipped (no Wi-Fi)");
  }

  Serial.println("-----------------------------------------------");
}

// ---------- loop ----------
void loop() {
  unsigned long now = millis();

  if (SIMULATE) simulateData(now);
  updateDemo(now);

  // --- link loss detection ---
  bool gasLost  = !haveGas  || (now - lastGas  > LINK_TIMEOUT_MS);
  bool bandLost = !haveBand || (now - lastBand > LINK_TIMEOUT_MS);
  bool gasWarm  = !gasLost && gas.level == 255;   // pit node still warming up

  // --- LED decision ---
  bool red = false;
  if (!gasLost  && gas.level  == 4)  red = true;   // GAS DANGER
  if (!bandLost && band.state == 2)  red = true;   // MAN DOWN
  if (!bandLost && band.sos)         red = true;   // SOS

  bool yellow = false;
  const char* why = "";
  if (!red) {
    if (gasLost)                    { yellow = true; why = "gas link lost"; }
    else if (bandLost)              { yellow = true; why = "band link lost"; }
    else if (gasWarm)               { yellow = true; why = "pit node warming up"; }
    else if (gas.level == 1)        { yellow = true; why = "gas RISING"; }
    else if (gas.level == 2)        { yellow = true; why = "gas SENSOR FAULT (check MQ wiring)"; }
    else if (gas.level == 3)        { yellow = true; why = "gas WARNING"; }
    else if (band.state == 1)       { yellow = true; why = "band no movement"; }
    else if (band.heat)             { yellow = true; why = "band HEAT"; }
    else if (band.tooDeep)          { yellow = true; why = "band TOO DEEP"; }
  }

  setLEDs(red, yellow);
  updateBuzzer(now, red, yellow, gasWarm);

  // --- Firebase push every 2 s ---
  if (now - lastFirebase >= FIREBASE_EVERY_MS) {
    lastFirebase = now;
    pushFirebase(now);
  }

  // --- status line every 1 s ---
  if (now - lastStatus >= STATUS_EVERY_MS) {
    lastStatus = now;

    Serial.print(gasLost ? "GAS none" : "GAS ok");
    Serial.printf(" (rx=%lu) lvl=%d idx=%.2f/%.2f/%.2f/%.2f T=%.1f",
                  gasCount, gas.level,
                  gas.idx[0], gas.idx[1], gas.idx[2], gas.idx[3], gas.temp);

    Serial.print(bandLost ? " | BAND none" : " | BAND ok");
    Serial.printf(" (rx=%lu) state=%d sos=%d heat=%d deep=%d depth=%.1f(+demo %.1f)",
                  bandCount, band.state, band.sos, band.heat, band.tooDeep,
                  band.depth, demoDepth);

    Serial.printf(" | WiFi ch=%d", WiFi.channel());
    Serial.printf(" | NTP=%s", nowSec() ? "ok" : "no");
    Serial.printf(" | %s", red ? "RED" : (yellow ? "YELLOW" : "GREEN"));
    if (yellow) Serial.printf(" (%s)", why);
    Serial.println();
  }

  delay(5);
}
