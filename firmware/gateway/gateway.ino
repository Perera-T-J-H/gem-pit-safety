//Add gateway pins
// In Wokwi there is no ESP-NOW, so you TYPE messages in the Serial Monitor:
//   BAND B-01 SOS        (also: MANDOWN, HEAT, DEEP, OK)
//   NODE N-01 0.5 0.4 2.8   (gas index: CO CO2 CH4)
// Pins: OLED SDA=21 SCL=22 | buzzer=25 | green=27 | yellow=14 | red=26 | ack button=33

#include <Wire.h>
#include <Adafruit_SSD1306.h>

#define PIN_SDA    21
#define PIN_SCL    22
#define PIN_BUZZER 25
#define PIN_GREEN  27
#define PIN_YELLOW 14
#define PIN_RED    26
#define PIN_ACK    33

#define WARN_IDX   1.5
#define DANGER_IDX 2.5

// Set to 0 for 30 s.
#define TEST_MODE 1
#if TEST_MODE
  #define LOST_MS 20000
#else
  #define LOST_MS 30000
#endif

#define MAX_BANDS 3

Adafruit_SSD1306 oled(128, 64, &Wire, -1);
bool oledOK = false;

const char* LEVEL_NAME[] = { "OK", "WARNING", "DANGER" };

struct Band {
  bool used;
  char id[8];
  int level;            // 0 OK, 1 warning, 2 danger
  char reason[16];
  unsigned long lastSeen;
  bool lost;
};
Band bands[MAX_BANDS];

struct PitNode {
  bool used;
  char id[8];
  float co, co2, ch4;
  int level;
} node;

bool acked = false;
bool lastAck = false;

//Add gateway helper functions

// ---------- helpers ----------

int effLevel(const Band& b) { return b.lost ? max(b.level, 1) : b.level; }

const char* effReason(const Band& b) {
  if (b.lost && b.level < 1) return "SIGNAL LOST";
  return b.reason;
}

int overallLevel() {
  int m = 0;
  for (int i = 0; i < MAX_BANDS; i++) if (bands[i].used) m = max(m, effLevel(bands[i]));
  if (node.used) m = max(m, node.level);
  return m;
}

Band* findBand(const char* id) {
  for (int i = 0; i < MAX_BANDS; i++)
    if (bands[i].used && strcmp(bands[i].id, id) == 0) return &bands[i];
  for (int i = 0; i < MAX_BANDS; i++)
    if (!bands[i].used) {
      bands[i].used = true;
      strncpy(bands[i].id, id, 7);
      bands[i].id[7] = 0;
      bands[i].level = 0;
      bands[i].reason[0] = 0;
      bands[i].lastSeen = millis();
      bands[i].lost = false;
      return &bands[i];
    }
  return NULL;
}

bool parseStatus(const char* s, int& level, const char*& reason) {
  if (!strcmp(s, "OK"))      { level = 0; reason = "";             return true; }
  if (!strcmp(s, "HEAT"))    { level = 1; reason = "HEAT WARNING"; return true; }
  if (!strcmp(s, "DEEP"))    { level = 1; reason = "TOO DEEP";     return true; }
  if (!strcmp(s, "SOS"))     { level = 2; reason = "SOS PRESSED";  return true; }
  if (!strcmp(s, "MANDOWN")) { level = 2; reason = "MAN DOWN";     return true; }
  return false;
}

//Add serial test input

// ---------- serial test input ----------

void printHelp() {
  Serial.println("Type test messages in the Serial Monitor:");
  Serial.println("  BAND B-01 SOS      (also MANDOWN, HEAT, DEEP, OK)");
  Serial.println("  NODE N-01 0.5 0.4 2.8     (gas index: CO CO2 CH4)");
  Serial.println("  HELP");
}

void processLine(char* line) {
  for (char* p = line; *p; p++) *p = toupper(*p);
  char* save;
  char* tok[6];
  int n = 0;
  char* t = strtok_r(line, " \t\r\n", &save);
  while (t && n < 6) { tok[n++] = t; t = strtok_r(NULL, " \t\r\n", &save); }
  if (n == 0) return;

  if (!strcmp(tok[0], "BAND") && n >= 3) handleBand(tok[1], tok[2]);
  else if (!strcmp(tok[0], "NODE") && n >= 5) handleNode(tok[1], atof(tok[2]), atof(tok[3]), atof(tok[4]));
  else if (!strcmp(tok[0], "HELP")) printHelp();
  else Serial.println("Not understood. Type HELP.");
}

void readSerial() {
  static char buf[64];
  static int len = 0;
  while (Serial.available()) {
    char c = Serial.read();
    if (c == '\n' || c == '\r') {
      if (len > 0) { buf[len] = 0; processLine(buf); len = 0; }
    } else if (len < 63) {
      buf[len++] = c;
    }
  }
}

//Add gateway alarm outputs and OLED
// ---------- outputs ----------

void setOutputs(int level) {
  unsigned long now = millis();
  digitalWrite(PIN_GREEN,  level == 0 ? HIGH : LOW);
  digitalWrite(PIN_YELLOW, level == 1 ? ((now / 500) % 2 == 0) : LOW);
  if (level == 2) digitalWrite(PIN_RED, acked ? HIGH : ((now / 200) % 2 == 0));
  else            digitalWrite(PIN_RED, LOW);

  bool sound = false;
  int freq = 0;
  if (!acked) {
    if (level == 1 && now % 2000 < 150)  { sound = true; freq = 1500; }
    if (level == 2 && (now / 250) % 2 == 0) { sound = true; freq = 2500; }
  }
  if (sound) tone(PIN_BUZZER, freq);
  else       noTone(PIN_BUZZER);
}

void drawOled(int overall) {
  if (!oledOK) return;
  oled.clearDisplay();
  oled.setCursor(0, 0);
  oled.print("GATEWAY: "); oled.println(LEVEL_NAME[overall]);
  for (int i = 0; i < MAX_BANDS; i++) {
    if (bands[i].used) {
      oled.print(bands[i].id); oled.print(" ");
      oled.println(effLevel(bands[i]) == 0 ? "OK" : effReason(bands[i]));
    } else {
      oled.println("-");
    }
  }
  if (node.used) {
    const char* g = "CO";
    float w = node.co;
    if (node.co2 > w) { w = node.co2; g = "CO2"; }
    if (node.ch4 > w) { w = node.ch4; g = "CH4"; }
    oled.print(node.id); oled.print(" ");
    if (node.level == 0) oled.println("gas OK");
    else { oled.print(g); oled.print(" "); oled.println(w, 1); }
  } else {
    oled.println("-");
  }
  if (acked) oled.println("ACK: silenced");
  else if (overall > 0) oled.println("PRESS ACK BUTTON");
  oled.display();
}

//Add gateway setup and main loop

// ---------- setup / loop ----------

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_GREEN, OUTPUT);
  pinMode(PIN_YELLOW, OUTPUT);
  pinMode(PIN_RED, OUTPUT);
  pinMode(PIN_ACK, INPUT_PULLUP);       // pressed = LOW

  Wire.begin(PIN_SDA, PIN_SCL);
  oledOK = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.println(oledOK ? "OLED OK" : "OLED NOT found");
  if (oledOK) {
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setTextColor(SSD1306_WHITE);
  }

  // power-on self test
  digitalWrite(PIN_GREEN, HIGH);
  digitalWrite(PIN_YELLOW, HIGH);
  digitalWrite(PIN_RED, HIGH);
  tone(PIN_BUZZER, 2000);
  delay(300);
  noTone(PIN_BUZZER);

  printHelp();
}

void loop() {
  readSerial();

  // signal-lost check
  for (int i = 0; i < MAX_BANDS; i++) {
    if (bands[i].used && !bands[i].lost && millis() - bands[i].lastSeen > LOST_MS) {
      bands[i].lost = true;
      acked = false;
      Serial.printf("EVENT %s: SIGNAL LOST\n", bands[i].id);
      forwardToServer(String("{\"type\":\"band\",\"id\":\"") + bands[i].id +
                      "\",\"status\":\"LOST\",\"reason\":\"SIGNAL LOST\"}");
    }
  }

  int overall = overallLevel();

  // acknowledge button (act on the press, not while held)
  bool ack = (digitalRead(PIN_ACK) == LOW);
  if (ack && !lastAck && overall > 0) {
    acked = true;
    Serial.println("Alarm acknowledged by supervisor");
  }
  lastAck = ack;
  if (overall == 0) acked = false;

  setOutputs(overall);
  drawOled(overall);

  delay(50);
}
