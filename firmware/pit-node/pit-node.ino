// Pit node
// 3 potentiometers stand in for gas sensors: CO, CO2, CH4
// + SSD1306 OLED + DHT22 + buzzer + red/green LED + SOS push button
// v3: adds (1) early warning from rate of rise  -> slide 6
//          (2) combined risk score               -> slide 7
//     No MPU6050: impact / still-after-impact / depth are NOT in this version.
//
// Pins: CO pot=34 | CO2 pot=35 | CH4 pot=32 | OLED SDA=21 SCL=22
//       DHT22=13 | buzzer=25 | red LED=26 | green LED=27
//       SOS button=14 (other leg to GND, uses the internal pull-up)

#include <Wire.h>
#include <Adafruit_SSD1306.h>
#include <DHTesp.h>

#define PIN_CO     34
#define PIN_CO2    35
#define PIN_CH4    32
#define PIN_SDA    21
#define PIN_SCL    22
#define PIN_DHT    13      
#define PIN_BUZZER 25
#define PIN_RED    26
#define PIN_GREEN  27
#define PIN_SOS    14

// ---------- gas index ----------
// Gas index = reading / clean-air baseline.
// BASE_COUNTS = ADC reading (0-4095) that counts as "clean air".
// A pot at about 10% (400 counts) gives index 1.00. A pot fully left gives 0.00.
// Warning at 1.5 x baseline = 600 counts, danger at 2.5 x = 1000 counts.
#define BASE_COUNTS 400.0
#define WARN_IDX    1.5
#define DANGER_IDX  2.5

// ---------- SOS button ----------
#define SOS_HOLD_MS  10000   // SOS stays active for 10 s after the button is pressed

const int N = 3;
const int   GAS_PIN[N]  = { PIN_CO, PIN_CO2, PIN_CH4 };
const char* GAS_NAME[N] = { "CO", "CO2", "CH4" };

Adafruit_SSD1306 oled(128, 64, &Wire, -1);
DHTesp dht;

bool oledOK = false;
float tempC = NAN, hum = NAN;
unsigned long lastDht = 0, sosUntil = 0;

float idxNow[N];                 // latest gas index per channel

const char* LEVEL_NAME[] = { "OK", "WARNING", "DANGER" };

//Add gas reading and level functions

// average of 8 ADC reads, divided by the baseline
float readIndex(int pin) {
  long sum = 0;
  for (int i = 0; i < 8; i++) {
    sum += analogRead(pin);
    delayMicroseconds(200);
  }
  return (sum / 8.0) / BASE_COUNTS;
}

int levelOf(float idx) {
  if (idx >= DANGER_IDX) return 2;
  if (idx >= WARN_IDX)   return 1;
  return 0;
}

void setOutputs(int level) {
  unsigned long now = millis();
  if (level == 0) {                                   // safe: green on, quiet
    digitalWrite(PIN_GREEN, HIGH);
    digitalWrite(PIN_RED, LOW);
    noTone(PIN_BUZZER);
  } else if (level == 1) {                            // warning: slow red blink, short beep each second
    digitalWrite(PIN_GREEN, LOW);
    digitalWrite(PIN_RED, (now / 500) % 2 == 0);
    if (now % 1000 < 150) tone(PIN_BUZZER, 1500);
    else noTone(PIN_BUZZER);
  } else {                                            // danger / SOS: fast red blink, pulsing loud beep
    digitalWrite(PIN_GREEN, LOW);
    digitalWrite(PIN_RED, (now / 150) % 2 == 0);
    if ((now / 250) % 2 == 0) tone(PIN_BUZZER, 2500);
    else noTone(PIN_BUZZER);
  }
}

//Add pit node setup and main loop

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_RED, OUTPUT);
  pinMode(PIN_GREEN, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_SOS, INPUT_PULLUP);
  analogSetAttenuation(ADC_11db);                     // read the full 0-3.3 V range

  Wire.begin(PIN_SDA, PIN_SCL);
  dht.setup(PIN_DHT, DHTesp::DHT22);

  oledOK = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.println(oledOK ? "OLED OK" : "OLED NOT found");
  if (oledOK) {
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setTextColor(SSD1306_WHITE);
  }

  // power-on self test
  digitalWrite(PIN_RED, HIGH);
  digitalWrite(PIN_GREEN, HIGH);
  tone(PIN_BUZZER, 2000);
  delay(300);
  noTone(PIN_BUZZER);
}

void loop() {
  // 1. read the gas channels
  float maxIdx = 0;
  int worstLevel = 0;
  int lvl[N];
  for (int i = 0; i < N; i++) {
    idxNow[i] = readIndex(GAS_PIN[i]);
    lvl[i] = levelOf(idxNow[i]);
    if (lvl[i] > worstLevel) worstLevel = lvl[i];
    if (idxNow[i] > maxIdx) maxIdx = idxNow[i];
  }

  // 2. temperature and humidity (DHT22: one read every 2 s)
  if (millis() - lastDht > 2000) {
    lastDht = millis();
    TempAndHumidity d = dht.getTempAndHumidity();
    if (dht.getStatus() == DHTesp::ERROR_NONE) {
      tempC = d.temperature;
      hum = d.humidity;
    } else {
      Serial.print("DHT error: ");
      Serial.println(dht.getStatusString());
    }
  }

  // 3. SOS button (stays active for SOS_HOLD_MS so it is easy to screenshot)
  if (digitalRead(PIN_SOS) == LOW) sosUntil = millis() + SOS_HOLD_MS;
  bool sos = millis() < sosUntil;

  setOutputs(sos ? 2 : worstLevel);

  // 5. OLED
  if (oledOK) {
    oled.clearDisplay();
    oled.setCursor(0, 0);
    oled.print("PIT NODE: "); oled.println(LEVEL_NAME[worstLevel]);
    for (int i = 0; i < N; i++) {
      oled.print(GAS_NAME[i]); oled.print(" idx: "); oled.print(idxNow[i], 2);
      oled.print(" "); oled.println(LEVEL_NAME[lvl[i]]);
    }
    oled.print("Temp: "); oled.print(tempC, 1); oled.println(" C");
    oled.print("Hum:  "); oled.print(hum, 0);   oled.println(" %");
    if (sos) oled.println("SOS PRESSED");
    oled.display();
  }

  delay(100);
}

//Add pit node setup and main loop

void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_RED, OUTPUT);
  pinMode(PIN_GREEN, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_SOS, INPUT_PULLUP);
  analogSetAttenuation(ADC_11db);                     // read the full 0-3.3 V range

  Wire.begin(PIN_SDA, PIN_SCL);
  dht.setup(PIN_DHT, DHTesp::DHT22);

  oledOK = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);
  Serial.println(oledOK ? "OLED OK" : "OLED NOT found");
  if (oledOK) {
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setTextColor(SSD1306_WHITE);
  }

  // power-on self test
  digitalWrite(PIN_RED, HIGH);
  digitalWrite(PIN_GREEN, HIGH);
  tone(PIN_BUZZER, 2000);
  delay(300);
  noTone(PIN_BUZZER);
}

void loop() {
  // 1. read the gas channels
  float maxIdx = 0;
  int worstLevel = 0;
  int lvl[N];
  for (int i = 0; i < N; i++) {
    idxNow[i] = readIndex(GAS_PIN[i]);
    lvl[i] = levelOf(idxNow[i]);
    if (lvl[i] > worstLevel) worstLevel = lvl[i];
    if (idxNow[i] > maxIdx) maxIdx = idxNow[i];
  }

  // 2. temperature and humidity (DHT22: one read every 2 s)
  if (millis() - lastDht > 2000) {
    lastDht = millis();
    TempAndHumidity d = dht.getTempAndHumidity();
    if (dht.getStatus() == DHTesp::ERROR_NONE) {
      tempC = d.temperature;
      hum = d.humidity;
    } else {
      Serial.print("DHT error: ");
      Serial.println(dht.getStatusString());
    }
  }

  // 3. SOS button (stays active for SOS_HOLD_MS so it is easy to screenshot)
  if (digitalRead(PIN_SOS) == LOW) sosUntil = millis() + SOS_HOLD_MS;
  bool sos = millis() < sosUntil;

  setOutputs(sos ? 2 : worstLevel);

  // 5. OLED
  if (oledOK) {
    oled.clearDisplay();
    oled.setCursor(0, 0);
    oled.print("PIT NODE: "); oled.println(LEVEL_NAME[worstLevel]);
    for (int i = 0; i < N; i++) {
      oled.print(GAS_NAME[i]); oled.print(" idx: "); oled.print(idxNow[i], 2);
      oled.print(" "); oled.println(LEVEL_NAME[lvl[i]]);
    }
    oled.print("Temp: "); oled.print(tempC, 1); oled.println(" C");
    oled.print("Hum:  "); oled.print(hum, 0);   oled.println(" %");
    if (sos) oled.println("SOS PRESSED");
    oled.display();
  }

  delay(100);
}
