// PIT NODE - classic ESP32 (Board: ESP32 Dev Module)
// 4 MQ sensors + DHT22 + 3 LEDs + buzzer + I2C LCD 16x2, sends data by ESP-NOW broadcast
// MQ AO -> 10k -> junction -> 10k -> GND, junction to the GPIO
// MQ-135 -> 34, MQ-4 -> 35, MQ-7 -> 32, MQ-2 -> 33 (all ADC1 pins)
// DHT22 -> 4 | GREEN 5 | YELLOW 18 | RED 19 | BUZZER 23 | LCD SDA 21, SCL 22
#include <esp_system.h>
#include <Wire.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>

// ESP-NOW channel — MUST match the surface node's Wi-Fi channel
#define WIFI_CHANNEL 1

// ---------- pins ----------
#define DHT_PIN      4
#define GREEN_PIN    5
#define YELLOW_PIN   18
#define RED_PIN      19
#define BUZZER_PIN   23
#define SDA_PIN      21
#define SCL_PIN      22

// ---------- settings ----------
#define DHT_TYPE        DHT22
#define DHT_EVERY_MS    2000
#define LCD_ADDR        0x27     // try 0x3F if the screen stays blank
#define BUZZER_ENABLED  true     // set false to mute

#define WARMUP_S     300         // 5 min. Use 20 while testing the radio link, then back to 300
#define LOOP_MS      200
#define PRINT_EVERY  3
#define ATTACK       0.6
#define RELEASE      0.08
#define RISE_FLAG    0.15

// alert levels, higher = worse
#define LV_OK      0
#define LV_RISING  1
#define LV_FAULT   2
#define LV_WARNING 3
#define LV_DANGER  4
#define LV_WARMUP  255           // sent while warming up (surface shows yellow)

// ---------- ESP-NOW ----------
uint8_t BCAST[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
typedef struct __attribute__((packed)) {
  uint8_t type;      // 1 = gas
  uint8_t level;
  float idx[4];      // MQ135, MQ4, MQ7, MQ2
  float temp, hum;
} GasPacket;
unsigned long lastSend = 0;
unsigned long sendOk = 0, sendFail = 0;
bool nowOK = false;

DHT dht(DHT_PIN, DHT_TYPE);
LiquidCrystal_I2C lcd(LCD_ADDR, 16, 2);
float temperature = NAN, humidity = NAN;
unsigned long lastDht = 0;

struct Sensor {
  const char* name;
  const char* shortName;
  int   pin;
  float warnIdx;
  float dangerIdx;
  float baseline;
  float smooth;
  float hist[5];
  int   hPos;
  float raw;
  float idx;
  int   level;
  const char* status;
};

Sensor sensors[4] = {
  {"MQ135", "135", 34, 1.5, 2.5},
  {"MQ4",   "4",   35, 1.5, 2.5},
  {"MQ7",   "7",   32, 1.5, 2.5},
  {"MQ2",   "2",   33, 1.5, 2.5},
};
const int N = 4;

// ---------- ESP-NOW helpers ----------
void initNow() {
  WiFi.mode(WIFI_STA);
  delay(100);

  // Force the radio to the same channel as the surface node
  esp_wifi_set_channel(WIFI_CHANNEL, WIFI_SECOND_CHAN_NONE);

  Serial.printf("Pit node MAC: %s  channel=%d\n", WiFi.macAddress().c_str(), WIFI_CHANNEL);

  if (esp_now_init() != ESP_OK) {
    Serial.println("ESP-NOW init FAILED");
    return;
  }
  esp_now_peer_info_t p = {};
  memcpy(p.peer_addr, BCAST, 6);
  p.channel = 0;   // use current channel (WIFI_CHANNEL)
  p.encrypt = false;
  if (esp_now_add_peer(&p) != ESP_OK) {
    Serial.println("ESP-NOW add peer FAILED");
    return;
  }
  nowOK = true;
  Serial.println("ESP-NOW ready (broadcast)");
}

void sendGas(uint8_t level) {
  if (!nowOK) return;
  GasPacket g = {};
  g.type = 1;
  g.level = level;
  for (int i = 0; i < N; i++) g.idx[i] = sensors[i].idx;
  g.temp = temperature;
  g.hum = humidity;
  esp_err_t r = esp_now_send(BCAST, (uint8_t*)&g, sizeof(g));
  if (r == ESP_OK) sendOk++; else sendFail++;
  if (r != ESP_OK || sendOk % 10 == 1)
    Serial.printf("[ESP-NOW] send %s  (ok=%lu fail=%lu)\n", r == ESP_OK ? "OK" : "FAIL", sendOk, sendFail);
}

// ---------- helpers ----------
float readRaw(int pin) {                 // median of 15 reads
  int v[15];
  for (int i = 0; i < 15; i++) { v[i] = analogRead(pin); delayMicroseconds(300); }
  for (int i = 1; i < 15; i++) {
    int k = v[i], j = i - 1;
    while (j >= 0 && v[j] > k) { v[j + 1] = v[j]; j--; }
    v[j + 1] = k;
  }
  return v[7];
}

void updateDht() {
  if (millis() - lastDht < DHT_EVERY_MS) return;
  lastDht = millis();
  float t = dht.readTemperature();
  float h = dht.readHumidity();
  if (!isnan(t)) temperature = t;
  if (!isnan(h)) humidity = h;
}

void lcdLine(int row, const char* text) {
  char buf[17];
  snprintf(buf, sizeof(buf), "%-16s", text);
  lcd.setCursor(0, row);
  lcd.print(buf);
}

void buzzer(bool on) { digitalWrite(BUZZER_PIN, (on && BUZZER_ENABLED) ? HIGH : LOW); }

void setOutputs(int level) {
  bool g = false, y = false, r = false, b = false;
  unsigned long t = millis();
  switch (level) {
    case LV_DANGER:  r = true;              b = ((t / 150) % 2 == 0); break;
    case LV_WARNING: y = true;              b = ((t % 1000) < 150);   break;
    case LV_FAULT:   r = ((t / 500) % 2 == 0);                        break;
    case LV_RISING:  y = ((t / 300) % 2 == 0);                        break;
    default:         g = true;                                        break;
  }
  digitalWrite(GREEN_PIN,  g);
  digitalWrite(YELLOW_PIN, y);
  digitalWrite(RED_PIN,    r);
  buzzer(b);
}

void updateSensor(Sensor &s) {
  s.raw = readRaw(s.pin);

  float a = (s.raw > s.smooth) ? ATTACK : RELEASE;
  s.smooth += (s.raw - s.smooth) * a;

  s.idx = s.smooth / s.baseline;
  if (s.idx < 1.10) s.baseline += (s.smooth - s.baseline) * 0.003;
  s.idx = s.smooth / s.baseline;

  float old = s.hist[s.hPos];
  s.hist[s.hPos] = s.smooth;
  s.hPos = (s.hPos + 1) % 5;
  bool rising = (s.smooth - old) / s.baseline > RISE_FLAG;

  if (s.raw <= 5)                { s.status = "FAULT(0)";   s.level = LV_FAULT;   }
  else if (s.raw >= 4090)        { s.status = "FAULT(max)"; s.level = LV_FAULT;   }
  else if (s.idx >= s.dangerIdx) { s.status = "DANGER";     s.level = LV_DANGER;  }
  else if (s.idx >= s.warnIdx)   { s.status = "WARNING";    s.level = LV_WARNING; }
  else if (rising)               { s.status = "RISING";     s.level = LV_RISING;  }
  else                           { s.status = "ok";         s.level = LV_OK;      }
}

void updateLcd(int level, Sensor* worst) {
  static unsigned long lastLcd = 0;
  if (millis() - lastLcd < 500) return;
  lastLcd = millis();

  char l1[24], l2[24];
  if (level == LV_DANGER || level == LV_WARNING) {
    snprintf(l1, sizeof(l1), "%s", level == LV_DANGER ? "!! DANGER !!" : "WARNING");
    snprintf(l2, sizeof(l2), "%s idx %.2f", worst->name, worst->idx);
  } else if (level == LV_FAULT) {
    snprintf(l1, sizeof(l1), "SENSOR FAULT");
    snprintf(l2, sizeof(l2), "%s check wire", worst->name);
  } else if ((millis() / 3000) % 2 == 0) {
    if (isnan(temperature)) snprintf(l1, sizeof(l1), "DHT: no data");
    else snprintf(l1, sizeof(l1), "T:%.1fC H:%.0f%%", temperature, humidity);
    if (level == LV_RISING) snprintf(l2, sizeof(l2), "Rising: %s", worst->name);
    else snprintf(l2, sizeof(l2), "Air OK");
  } else {
    snprintf(l1, sizeof(l1), "%s:%.2f %s:%.2f",
             sensors[0].shortName, sensors[0].idx, sensors[1].shortName, sensors[1].idx);
    snprintf(l2, sizeof(l2), "%s:%.2f %s:%.2f",
             sensors[2].shortName, sensors[2].idx, sensors[3].shortName, sensors[3].idx);
  }
  lcdLine(0, l1);
  lcdLine(1, l2);
}

// ---------- setup ----------
void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(GREEN_PIN, OUTPUT);
  pinMode(YELLOW_PIN, OUTPUT);
  pinMode(RED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  Wire.begin(SDA_PIN, SCL_PIN);
  lcd.init();
  lcd.backlight();
  lcdLine(0, "Gas monitor");
  lcdLine(1, "Starting...");

  // output self-test: all LEDs on and one short beep
  digitalWrite(GREEN_PIN, HIGH); digitalWrite(YELLOW_PIN, HIGH); digitalWrite(RED_PIN, HIGH);
  buzzer(true); delay(200); buzzer(false);
  delay(500);
  digitalWrite(GREEN_PIN, LOW); digitalWrite(YELLOW_PIN, LOW); digitalWrite(RED_PIN, LOW);

  analogReadResolution(12);
  for (int i = 0; i < N; i++) analogSetPinAttenuation(sensors[i].pin, ADC_11db);
  dht.begin();

  Serial.printf("\nBOOT reset reason = %d (1 = power-on, 9 = brownout, 4 = crash)\n",
                (int)esp_reset_reason());
  initNow();
  Serial.println("Keep all sensors in clean air during warm-up.");

  for (int i = 0; i < N; i++) sensors[i].smooth = readRaw(sensors[i].pin);

  for (int sec = WARMUP_S; sec > 0; sec--) {
    for (int i = 0; i < N; i++)
      sensors[i].smooth += (readRaw(sensors[i].pin) - sensors[i].smooth) * 0.2;
    updateDht();

    digitalWrite(YELLOW_PIN, sec % 2);
    char l1[24], l2[24];
    snprintf(l1, sizeof(l1), "Warm-up %3d s", sec);
    if (isnan(temperature)) snprintf(l2, sizeof(l2), "Keep clean air");
    else snprintf(l2, sizeof(l2), "T:%.1fC H:%.0f%%", temperature, humidity);
    lcdLine(0, l1);
    lcdLine(1, l2);

    sendGas(LV_WARMUP);                           // link is alive during warm-up

    if (sec % 10 == 0) {
      Serial.printf("WARMUP %3d s", sec);
      for (int i = 0; i < N; i++) Serial.printf(" | %s=%.0f", sensors[i].name, sensors[i].smooth);
      Serial.printf(" | T=%.1fC H=%.0f%%\n", temperature, humidity);
    }
    delay(1000);
  }
  digitalWrite(YELLOW_PIN, LOW);

  for (int i = 0; i < N; i++) {
    Sensor &s = sensors[i];
    s.baseline = max(s.smooth, 1.0f);
    for (int k = 0; k < 5; k++) s.hist[k] = s.smooth;
    s.hPos = 0;
    s.idx = 1.0;
    Serial.printf("%s baseline set: %.0f counts%s\n", s.name, s.baseline,
                  s.baseline < 30 ? "  <-- NO SIGNAL, check wiring" :
                  s.baseline > 4000 ? "  <-- SATURATED, check divider" : "");
  }
  if (isnan(temperature)) Serial.println("DHT22: no reading yet, check wiring and the 10k pull-up.");
  lcd.clear();
}

// ---------- loop ----------
unsigned long lastSense = 0;
int printCnt = 0;
int overall = LV_OK;
Sensor* worst = &sensors[0];

void loop() {
  updateDht();

  if (millis() - lastSense >= LOOP_MS) {
    lastSense = millis();

    overall = LV_OK;
    worst = &sensors[0];
    for (int i = 0; i < N; i++) {
      updateSensor(sensors[i]);
      if (sensors[i].level > overall ||
          (sensors[i].level == overall && sensors[i].idx > worst->idx)) {
        overall = sensors[i].level;
        worst = &sensors[i];
      }
    }

    if (++printCnt >= PRINT_EVERY) {
      printCnt = 0;
      for (int i = 0; i < N; i++) {
        Sensor &s = sensors[i];
        Serial.printf("%s raw=%4.0f idx=%.2f %-10s | ", s.name, s.raw, s.idx, s.status);
      }
      if (isnan(temperature)) Serial.println("DHT: no data");
      else Serial.printf("T=%.1fC H=%.0f%%\n", temperature, humidity);
    }
  }

  if (millis() - lastSend >= 1000) {              // send to the surface node every second
    lastSend = millis();
    sendGas((uint8_t)overall);
  }

  setOutputs(overall);
  updateLcd(overall, worst);
  delay(10);
}
