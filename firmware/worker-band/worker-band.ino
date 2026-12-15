// BAND - ESP32-C3 Mini (Board: ESP32C3 Dev Module, USB CDC On Boot: Enabled)
// ADXL345 + BMP280 + OLED on I2C (SDA 6, SCL 7), button on GPIO 1, buzzer on GPIO 3
// Sends BandPacket by ESP-NOW broadcast, listens to pit node GasPacket broadcasts.
// Band waits in ST_WAITING until pit node finishes warm-up (level != 255).
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <Adafruit_BMP280.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>

#define PIN_SDA 6
#define PIN_SCL 7
#define PIN_BTN 1
#define PIN_BUZZER 3

// ESP-NOW channel — must match surface and pit node
#define WIFI_CHANNEL 1

// C3 Mini boards often have a badly matched antenna; full power can hurt.
// Try WIFI_POWER_8_5dBm first. If still no packets, try WIFI_POWER_5dBm or WIFI_POWER_11dBm.
#define BAND_TX_POWER WIFI_POWER_8_5dBm

// Wait for pit node warm-up before starting detection
#define WAIT_FOR_PIT 1
// 0 = wait forever; otherwise millis since boot fallback
#define PIT_WAIT_TIMEOUT_MS 0

// Set 0 to run without ADXL345 for radio/OLED test
#define REQUIRE_ADXL 1

#define OLED_ADDR   0x3C
#define SCREEN_W    128
#define SCREEN_H    64
#define OLED_EVERY_MS 400

#define USE_BUZZER  0
#define BUZZ_HZ     2000

#define SOS_HOLD_MS         2000
#define DOUBLE_GAP_MS       400

#define IMPACT_G            3.0
#define IMPACT_DEBOUNCE_MS  300
#define FREEFALL_G          0.5
#define FREEFALL_WINDOW_MS  1000
#define WORK_IMPACTS        3
#define WORK_WINDOW_MS      30000

#define MOTION_BAND         0.12
#define IMPACT_STILL_MS     10000
#define NOMOTION_MS         20000
#define IMPACT_MEMORY_MS    15000

#define COUNTDOWN_MS        8000
#define COUNTDOWN_MOVE_G    0.30
#define REST_MS             30000
#define SHAKE_G             1.8
#define SHAKE_COUNT         3
#define SHAKE_WINDOW_MS     3000
#define SHAKE_GAP_MS        150

#define PA_PER_METRE        11.8
#define DEPTH_MAX_M         10.0

#define HEAT_C              38.0
#define HEAT_HYST_C         1.0
#define SIM_HEAT_STEP_C     10.0

// NOTE: keep ST_ACTIVE=0, ST_COUNTDOWN=1, ST_MANDOWN=2 for gateway compatibility.
// ST_WAITING is internal to the band (sent as state 0 to gateway).
enum State { ST_ACTIVE, ST_COUNTDOWN, ST_MANDOWN, ST_WAITING };
enum BtnEvent { BTN_NONE, BTN_SHORT, BTN_DOUBLE, BTN_SOS };

uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};

typedef struct __attribute__((packed)) {
  uint8_t type;      // 2 = band
  uint8_t state;     // 0 active, 1 countdown, 2 man down
  uint8_t sos, heat, tooDeep;
  float depth, temp;
} BandPacket;

typedef struct __attribute__((packed)) {
  uint8_t type;      // 1 = gas
  uint8_t level;     // 0 OK, 1 RISING, 2 FAULT, 3 WARNING, 4 DANGER, 255 WARMUP
  float idx[4];
  float temp, hum;
} GasPacket;

unsigned long lastSend = 0;
unsigned long sendOk = 0, sendFail = 0;
bool nowOK = false;

GasPacket pitGas = {};
volatile bool havePit = false;
volatile unsigned long lastPit = 0;
volatile unsigned long pitCount = 0;

State state = ST_ACTIVE;
unsigned long stateStart = 0;
const char* NAMES[] = {"ACTIVE", "COUNTDOWN", "MAN DOWN", "WAIT PIT"};

Adafruit_SSD1306 oled(SCREEN_W, SCREEN_H, &Wire, -1);
bool oledOK = false;
unsigned long lastOled = 0;

uint8_t addr = 0;
bool adxlOK = false;
float scaleG = 1.0;
float vx = 0, vy = 0, vz = 0;
float rx = 0, ry = 0, rz = 0;
float relG = 0, peakG = 0, minG = 9;

unsigned long stillSince = 0, lastImpact = 0, restUntil = 0, lastPrint = 0;
unsigned long freeFallAt = 0, lastImpactEvent = 0;
unsigned long impactLog[WORK_IMPACTS] = {0};
int impactIdx = 0;
const char* reason = "";
bool sosActive = false;

unsigned long shakeTimes[SHAKE_COUNT] = {0};
int shakeIdx = 0;
unsigned long lastShake = 0;

Adafruit_BMP280 bmp(&Wire);
bool bmpOK = false;
float refPa = 0, smoothPa = 0, depthM = 0;
float simDepthM = 0;
bool tooDeep = false;
unsigned long lastBmp = 0;

float tempC = NAN;
float simHeatC = 0;
bool heatWarn = false;
unsigned long lastTemp = 0;

void setState(State s, const char* why) {
  state = s;
  stateStart = millis();
  Serial.printf(">>> %s  (%s)\n", NAMES[s], why);
}

#if ESP_ARDUINO_VERSION_MAJOR >= 3
void onRecv(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  (void)info;
  if (len >= 1 && data[0] == 1 && len == (int)sizeof(GasPacket)) {
    memcpy(&pitGas, data, sizeof(pitGas));
    lastPit = millis();
    pitCount++;
    havePit = true;
  }
}
#else
void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
  (void)mac;
  if (len >= 1 && data[0] == 1 && len == (int)sizeof(GasPacket)) {
    memcpy(&pitGas, data, sizeof(pitGas));
    lastPit = millis();
    pitCount++;
    havePit = true;
  }
}
#endif

const char* pitStatus() {
  if (!havePit || millis() - lastPit > 5000) return "LOST";
  if (pitGas.level == 255) return "WARMUP";
  if (pitGas.level == 4)   return "DANGER";
  if (pitGas.level >= 1)   return "WARN";
  return "OK";
}

// The channel the radio is REALLY on (not just the constant we asked for)
uint8_t realChannel() {
  uint8_t ch = 0;
  wifi_second_chan_t sc;
  esp_wifi_get_channel(&ch, &sc);
  return ch;
}

void initNow() {
  WiFi.mode(WIFI_STA);
  delay(100);

  // Lower TX power: helps many ESP32-C3 Mini boards with weak/mismatched antennas
  WiFi.setTxPower(BAND_TX_POWER);

  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.printf("Band MAC: %s  requested channel=%d\n", WiFi.macAddress().c_str(), WIFI_CHANNEL);
  Serial.printf("Band REAL channel = %d  (must be %d)\n", realChannel(), WIFI_CHANNEL);
  Serial.printf("Band TX power setting = %d (units of 0.25 dBm)\n", (int)WiFi.getTxPower());

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
    return;
  }
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, BCAST, 6);
  p.channel = WIFI_CHANNEL;   // explicit channel 1
  p.encrypt = false;
  if (esp_now_add_peer(&p) != ESP_OK) {
    Serial.println("ESP-NOW add peer FAILED");
    return;
  }
  esp_now_register_recv_cb(onRecv);
  nowOK = true;
  Serial.println("ESP-NOW ready (broadcast, listening for pit GasPacket)");
}

void sendBand() {
  if (!nowOK) return;
  BandPacket b = {};
  b.type = 2;
  // Hide internal WAIT state from gateway -> send state 0 until active
  b.state = (state == ST_WAITING) ? 0 : (uint8_t)state;
  b.sos = sosActive;
  b.heat = heatWarn;
  b.tooDeep = tooDeep;
  b.depth = depthM;
  b.temp = tempC + simHeatC;
  esp_err_t r = esp_now_send(BCAST, (uint8_t*)&b, sizeof(b));
  if (r == ESP_OK) sendOk++; else sendFail++;
  if (r != ESP_OK || sendOk % 20 == 1)
    Serial.printf("[ESP-NOW] send %s  (ok=%lu fail=%lu) size=%u ch=%u\n",
                  r == ESP_OK ? "OK" : "FAIL", sendOk, sendFail,
                  (unsigned)sizeof(b), realChannel());
}

void buzzInit() {
#if USE_BUZZER
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcAttach(PIN_BUZZER, BUZZ_HZ, 8);
  #else
    ledcSetup(0, BUZZ_HZ, 8);
    ledcAttachPin(PIN_BUZZER, 0);
  #endif
#endif
}

void buzzTone(int hz) {
#if USE_BUZZER
  #if ESP_ARDUINO_VERSION_MAJOR >= 3
    ledcWriteTone(PIN_BUZZER, hz);
  #else
    ledcWriteTone(0, hz);
  #endif
#endif
}

void buzzUpdate(unsigned long now) {
#if USE_BUZZER
  bool on = false;
  if (sosActive || state == ST_MANDOWN)  on = (now / 150) % 2;
  else if (state == ST_COUNTDOWN)        on = (now / 500) % 2;
  else if (heatWarn || tooDeep)          on = (now % 2000) < 200;
  buzzTone(on ? BUZZ_HZ : 0);
#endif
}

void drawOled(unsigned long now, bool resting) {
  if (!oledOK) return;

  const char* head = "OK";
  if (sosActive)                 head = "SOS";
  else if (state == ST_MANDOWN)  head = "MAN DOWN";
  else if (state == ST_COUNTDOWN) head = "FALL?";
  else if (state == ST_WAITING)  head = "WAIT PIT";
  else if (heatWarn)             head = "HEAT";
  else if (tooDeep)              head = "TOO DEEP";

  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);

  oled.setTextSize(2);
  oled.setCursor(0, 0);
  oled.print(head);

  oled.setTextSize(1);
  int y = 20;
  if (state == ST_COUNTDOWN) {
    oled.setCursor(0, y);
    oled.printf("Press btn: %lus", (COUNTDOWN_MS - (now - stateStart)) / 1000 + 1);
    y += 10;
  } else if (state == ST_MANDOWN) {
    oled.setCursor(0, y);
    oled.print("Btn or shake x3");
    y += 10;
  } else if (state == ST_WAITING) {
    oled.setCursor(0, y);
    oled.print("Pit warming...");
    y += 10;
  }
  if (y < SCREEN_H - 7) {
    oled.setCursor(0, y);
    if (bmpOK) oled.printf("Depth %.1f m", depthM); else oled.print("Depth n/a");
    y += 10;
  }
  if (y < SCREEN_H - 7) {
    oled.setCursor(0, y);
    if (bmpOK) oled.printf("Temp  %.1f C", tempC + simHeatC); else oled.print("Temp n/a");
    y += 10;
  }
  if (y < SCREEN_H - 7) {
    oled.setCursor(0, y);
    oled.printf("P:%-6s g%.2f", pitStatus(), relG);
  }
  oled.display();
}

BtnEvent readButton() {
  static bool lastDown = false, sosFired = false;
  static unsigned long downAt = 0, pendingShortAt = 0;
  unsigned long now = millis();
  bool down = (digitalRead(PIN_BTN) == LOW);
  BtnEvent ev = BTN_NONE;

  if (down && !lastDown) { downAt = now; sosFired = false; }

  if (down && !sosFired && now - downAt >= SOS_HOLD_MS) {
    sosFired = true;
    pendingShortAt = 0;
    ev = BTN_SOS;
  }
  if (!down && lastDown && !sosFired && now - downAt >= 40) {
    if (pendingShortAt && now - pendingShortAt < DOUBLE_GAP_MS) { pendingShortAt = 0; ev = BTN_DOUBLE; }
    else pendingShortAt = now;
  }
  if (pendingShortAt && !down && now - pendingShortAt >= DOUBLE_GAP_MS) {
    pendingShortAt = 0;
    ev = BTN_SHORT;
  }
  lastDown = down;
  return ev;
}

bool shakeGesture(unsigned long now) {
  if (relG > SHAKE_G && now - lastShake > SHAKE_GAP_MS) {
    lastShake = now;
    shakeTimes[shakeIdx] = now;
    shakeIdx = (shakeIdx + 1) % SHAKE_COUNT;
    for (int i = 0; i < SHAKE_COUNT; i++)
      if (shakeTimes[i] == 0 || now - shakeTimes[i] > SHAKE_WINDOW_MS) return false;
    for (int i = 0; i < SHAKE_COUNT; i++) shakeTimes[i] = 0;
    return true;
  }
  return false;
}

bool probe(uint8_t a) {
  Wire.beginTransmission(a);
  Wire.write(0x00);
  if (Wire.endTransmission() != 0) return false;
  Wire.requestFrom(a, (uint8_t)1);
  if (Wire.available() && Wire.read() == 0xE5) { addr = a; return true; }
  return false;
}

void writeReg(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(addr);
  Wire.write(reg);
  Wire.write(val);
  Wire.endTransmission();
}

bool readXYZ(float &x, float &y, float &z) {
  if (!adxlOK) return false;
  Wire.beginTransmission(addr);
  Wire.write(0x32);
  if (Wire.endTransmission() != 0) return false;
  Wire.requestFrom(addr, (uint8_t)6);
  if (Wire.available() != 6) return false;
  int16_t ix = Wire.read() | (Wire.read() << 8);
  int16_t iy = Wire.read() | (Wire.read() << 8);
  int16_t iz = Wire.read() | (Wire.read() << 8);
  x = ix * 0.0039; y = iy * 0.0039; z = iz * 0.0039;
  return true;
}

void resetFallMemory(unsigned long now) {
  rx = vx; ry = vy; rz = vz;
  stillSince = now;
  lastImpact = 0;
}

bool startBMP() {
  const uint8_t addrs[] = {0x76, 0x77};
  const uint8_t ids[]   = {0x58, 0x56, 0x57, 0x60};
  for (uint8_t a : addrs)
    for (uint8_t id : ids)
      if (bmp.begin(a, id)) {
        Serial.printf("Pressure sensor found at 0x%02X (chip ID 0x%02X)\n", a, id);
        return true;
      }
  return false;
}

void setReference() {
  float sum = 0; int n = 0;
  for (int i = 0; i < 30; i++) {
    float p = bmp.readPressure();
    if (!isnan(p) && p > 30000) { sum += p; n++; }
    delay(30);
  }
  if (n == 0) { Serial.println("Could not read pressure."); return; }
  refPa = sum / n;
  smoothPa = refPa;
  depthM = simDepthM;
  tooDeep = false;
  Serial.printf(">>> Surface reference set: %.2f hPa (this counts as depth 0)\n", refPa / 100.0);
}

void showMessage(const char* l1, const char* l2) {
  if (!oledOK) return;
  oled.clearDisplay();
  oled.setTextColor(SSD1306_WHITE);
  oled.setTextSize(1);
  oled.setCursor(0, 0);  oled.println(l1);
  oled.setCursor(0, 14); oled.println(l2);
  oled.display();
}

void setup() {
  Serial.begin(115200);
  delay(1500);
  pinMode(PIN_BTN, INPUT_PULLUP);
  Wire.begin(PIN_SDA, PIN_SCL);
  Wire.setClock(400000);
  buzzInit();
  initNow();

  oledOK = oled.begin(SSD1306_SWITCHCAPVCC, OLED_ADDR);
  Serial.println(oledOK ? "OLED OK" : "OLED NOT found (the band still runs)");
  showMessage("Safety band", "Starting...");

  if (probe(0x53) || probe(0x1D)) {
    adxlOK = true;
    writeReg(0x31, 0x0B);
    writeReg(0x2C, 0x0B);
    writeReg(0x2D, 0x08);
    delay(100);
  } else {
    adxlOK = false;
    Serial.println("ADXL345 NOT found. Check VCC (3V3), GND, SDA=6, SCL=7, CS (3V3), SDO (GND).");
    showMessage("ADXL345 NOT found", "Check wiring");
#if REQUIRE_ADXL
    while (true) delay(1000);
#else
    Serial.println("REQUIRE_ADXL=0: continuing without ADXL345 (radio/OLED test)");
#endif
  }

  if (adxlOK) {
    Serial.println("Calibrating... keep the sensor still for 2 seconds");
    showMessage("Calibrating...", "Keep still 2 s");
    float sum = 0, sx = 0, sy = 0, sz = 0; int n = 0;
    for (int i = 0; i < 100; i++) {
      float x, y, z;
      if (readXYZ(x, y, z)) { sum += sqrt(x*x + y*y + z*z); sx += x; sy += y; sz += z; n++; }
      delay(20);
    }
    if (n > 0) { scaleG = 1.0 / (sum / n); rx = sx / n * scaleG; ry = sy / n * scaleG; rz = sz / n * scaleG; }
    stillSince = millis();
    Serial.printf("Resting total = %.2f g (now counts as 1.00)\n", 1.0 / scaleG);
  }

  bmpOK = startBMP();
  if (bmpOK) {
    bmp.setSampling(Adafruit_BMP280::MODE_NORMAL,
                    Adafruit_BMP280::SAMPLING_X2,
                    Adafruit_BMP280::SAMPLING_X16,
                    Adafruit_BMP280::FILTER_X16,
                    Adafruit_BMP280::STANDBY_MS_63);
    delay(500);
    showMessage("Setting surface", "depth = 0");
    setReference();
    tempC = bmp.readTemperature();
  } else {
    Serial.println("Pressure sensor NOT found. Depth and heat are off. (Check SDA=6, SCL=7, VCC 3V3, GND.)");
  }

  if (WAIT_FOR_PIT) {
    setState(ST_WAITING, "waiting for pit node warm-up");
  } else {
    setState(ST_ACTIVE, "WAIT_FOR_PIT=0");
  }

  Serial.println("Button:  short = I'm OK / clear   double = rest mode   hold 2 s = SOS");
  Serial.println("Shake:   shake the band 3 times to clear MAN DOWN");
  Serial.println("OLED:    last line P:<pit status>  g<band g>");
  Serial.println("-----------------------------------------------");
}

void loop() {
  unsigned long now = millis();

  // ----- ADXL345 -----
  if (adxlOK) {
    float x, y, z;
    if (readXYZ(x, y, z)) {
      vx = x * scaleG; vy = y * scaleG; vz = z * scaleG;
      relG = sqrt(vx*vx + vy*vy + vz*vz);
      if (relG > peakG) peakG = relG;
      if (relG < minG)  minG = relG;
    }
  } else {
    relG = 1.0;
    stillSince = now;
  }
  float motion = sqrt((vx-rx)*(vx-rx) + (vy-ry)*(vy-ry) + (vz-rz)*(vz-rz));

  // ----- BMP280 pressure -----
  if (bmpOK && now - lastBmp >= 100) {
    lastBmp = now;
    float pa = bmp.readPressure();
    if (!isnan(pa) && pa > 30000) {
      smoothPa += (pa - smoothPa) * 0.2;
      depthM = (smoothPa - refPa) / PA_PER_METRE + simDepthM;
      bool nowDeep = depthM > DEPTH_MAX_M;
      if (nowDeep && !tooDeep) Serial.printf(">>> TOO DEEP: %.1f m (limit %.1f m)\n", depthM, DEPTH_MAX_M);
      if (!nowDeep && tooDeep) Serial.printf(">>> back above the depth limit (%.1f m)\n", depthM);
      tooDeep = nowDeep;
    }
  }

  // ----- BMP280 temperature -----
  if (bmpOK && now - lastTemp >= 1000) {
    lastTemp = now;
    float t = bmp.readTemperature();
    if (!isnan(t) && t > -40 && t < 85) {
      tempC += (t - tempC) * 0.3;
      float shown = tempC + simHeatC;
      if (!heatWarn && shown > HEAT_C) {
        heatWarn = true;
        Serial.printf(">>> HEAT WARNING: %.1f C (limit %.1f C)\n", shown, HEAT_C);
      } else if (heatWarn && shown < HEAT_C - HEAT_HYST_C) {
        heatWarn = false;
        Serial.printf(">>> heat back to normal: %.1f C\n", shown);
      }
    }
  }

  // ----- inputs -----
  bool doShort = false, doDouble = false;

  BtnEvent b = readButton();
  if (b == BTN_SHORT)  doShort = true;
  if (b == BTN_DOUBLE) doDouble = true;
  if (b == BTN_SOS) { sosActive = true; Serial.println("*** SOS PRESSED"); }

  while (Serial.available()) {
    char ch = Serial.read();
    if (ch == 'c' || ch == 'C') doShort = true;
    else if (ch == 'r' || ch == 'R') doDouble = true;
    else if (ch == 's' || ch == 'S') {
      if (bmpOK) { setReference(); resetFallMemory(millis()); }
      else Serial.println("No pressure sensor.");
    }
    else if (ch == '+') { simDepthM += 1.0; Serial.printf(">>> simulated depth offset: %.0f m\n", simDepthM); }
    else if (ch == '-') { simDepthM -= 1.0; Serial.printf(">>> simulated depth offset: %.0f m\n", simDepthM); }
    else if (ch == '0') { simDepthM = 0;    Serial.println(">>> simulated depth offset cleared"); }
    else if (ch == 'h' || ch == 'H') {
      simHeatC = (simHeatC == 0) ? SIM_HEAT_STEP_C : 0;
      Serial.printf(">>> simulated heat offset: %+.0f C\n", simHeatC);
    }
  }

  if (doShort) {
    if (sosActive) { Serial.println(">>> SOS cleared"); sosActive = false; }
    if (state != ST_WAITING) setState(ST_ACTIVE, "button: I'm OK");
    resetFallMemory(now);
  }
  if (doDouble) {
    if (now < restUntil) { restUntil = 0; Serial.println(">>> REST MODE OFF"); }
    else { restUntil = now + REST_MS; Serial.printf(">>> REST MODE ON for %d s (no-motion check paused)\n", REST_MS / 1000); }
  }

  bool resting = now < restUntil;

  // ----- WAIT FOR PIT NODE WARM-UP -----
  if (state == ST_WAITING) {
    // Keep detection memory fresh; do not run fall / no-motion logic
    stillSince = now;
    lastImpact = 0;
    freeFallAt = 0;

    bool pitFresh = havePit && (now - lastPit < 5000);
    bool pitReady = pitFresh && (pitGas.level != 255);
    bool timeout  = (PIT_WAIT_TIMEOUT_MS > 0) && (now > (unsigned long)PIT_WAIT_TIMEOUT_MS);

    if (!WAIT_FOR_PIT || pitReady || timeout) {
      setState(ST_ACTIVE, pitReady ? "pit node warm-up done" :
                          timeout ? "pit wait timeout" : "pit wait disabled");
      resetFallMemory(now);
    }
  }

  if (state == ST_ACTIVE) {
    if (relG < FREEFALL_G) {
      if (freeFallAt == 0 || now - freeFallAt > 1500) Serial.printf("    free-fall seen (%.2f g)\n", relG);
      freeFallAt = now;
    }

    if (relG > IMPACT_G && now - lastImpactEvent > IMPACT_DEBOUNCE_MS) {
      lastImpactEvent = now;
      impactLog[impactIdx] = now;
      impactIdx = (impactIdx + 1) % WORK_IMPACTS;

      bool afterFreeFall = (freeFallAt != 0) && (now - freeFallAt < FREEFALL_WINDOW_MS);
      bool working = true;
      for (int i = 0; i < WORK_IMPACTS; i++)
        if (impactLog[i] == 0 || now - impactLog[i] > WORK_WINDOW_MS) working = false;

      if (afterFreeFall && !working) {
        lastImpact = now;
        Serial.printf("*** FALL-LIKE IMPACT: %.2f g (free-fall first)\n", relG);
      } else {
        Serial.printf("    impact %.2f g ignored (%s)\n", relG,
                      working ? "repeated hits = working" : "no free-fall before it");
      }
    }

    if (motion > MOTION_BAND) {
      rx = vx; ry = vy; rz = vz;
      stillSince = now;
    } else {
      rx += (vx - rx) * 0.002; ry += (vy - ry) * 0.002; rz += (vz - rz) * 0.002;
    }

    unsigned long stillFor = now - stillSince;
    bool hadImpact = (lastImpact != 0) && (stillSince >= lastImpact) && (stillSince - lastImpact < IMPACT_MEMORY_MS);
    unsigned long need = hadImpact ? IMPACT_STILL_MS : NOMOTION_MS;
    bool skip = resting && !hadImpact;

    if (!skip && stillFor >= need) {
      reason = hadImpact ? "fall-like impact, then no movement" : "no movement";
      setState(ST_COUNTDOWN, reason);
      Serial.println("    short press = I'm OK (or type 'c')");
    }
  }
  else if (state == ST_COUNTDOWN) {
    if (motion > COUNTDOWN_MOVE_G) {
      Serial.printf("    moving (change %.2f g) -> cancelled\n", motion);
      setState(ST_ACTIVE, "person is moving");
      resetFallMemory(now);
    } else if (now - stateStart >= COUNTDOWN_MS) {
      for (int i = 0; i < SHAKE_COUNT; i++) shakeTimes[i] = 0;
      setState(ST_MANDOWN, reason);
      Serial.println("    shake the band 3 times, or short press, to clear");
    }
  }
  else if (state == ST_MANDOWN) {
    if (shakeGesture(now)) {
      Serial.println(">>> MAN DOWN cleared by shake x3");
      setState(ST_ACTIVE, "shake x3: I'm OK");
      resetFallMemory(now);
    }
  }

  if (now - lastSend >= 500) {
    lastSend = now;
    sendBand();
  }

  buzzUpdate(now);
  if (now - lastOled >= OLED_EVERY_MS) {
    lastOled = now;
    drawOled(now, resting);
  }

  if (now - lastPrint > 500) {
    lastPrint = now;
    Serial.printf("[%-9s] g=%.2f (min %.2f, peak %.2f)  move=%.2f",
                  NAMES[state], relG, minG, peakG, motion);
    if (state == ST_ACTIVE) {
      Serial.printf("  still %.1f s%s", (now - stillSince) / 1000.0, resting ? "  [REST MODE]" : "");
    }
    if (state == ST_COUNTDOWN) Serial.printf("  cancel in %lu s", (COUNTDOWN_MS - (now - stateStart)) / 1000);
    if (sosActive) Serial.print("  [SOS]");
    Serial.printf("  | PIT:%s(rx=%lu) ch=%u", pitStatus(), pitCount, realChannel());
    if (bmpOK) {
      Serial.printf("  | p=%.2f hPa  depth=%.1f m%s", smoothPa / 100.0, depthM, tooDeep ? "  TOO DEEP" : "");
      Serial.printf("  | temp=%.1f C%s", tempC + simHeatC, heatWarn ? "  HEAT WARNING" : "");
    }
    Serial.println();
    peakG = 0; minG = 9;
  }
  delay(5);
}
