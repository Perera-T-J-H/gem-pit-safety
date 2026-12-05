//define pin
#include <Wire.h>
#include <Adafruit_MPU6050.h>
#include <Adafruit_BMP085.h>    
#include <Adafruit_SSD1306.h>
#include <DHTesp.h>

#define PIN_SDA    8
#define PIN_SCL    9
#define PIN_DHT    4
#define PIN_BUZZER 5
#define PIN_VIB    6
#define PIN_BTN    2

#define PA_PER_METRE 11.8
#define FALL_G       2.5     // impact threshold (g)
#define HEAT_C       38.0    // heat warning (deg C)
#define DEPTH_MAX_M  10.0    // too-deep warning (m)
#define HOLD_MS      3000    // keep an impact alarm on for 3 s

Adafruit_MPU6050 imu;
Adafruit_BMP085 bmp;
Adafruit_SSD1306 oled(128, 64, &Wire, -1);
DHTesp dht;

bool imuOK = false, bmpOK = false, oledOK = false;
float surfacePa = 0;
float tempC = NAN, hum = NAN;
unsigned long lastDht = 0;
unsigned long impactUntil = 0;
String status = "OK";

//band alarm output
void setAlarm(bool on) {
  digitalWrite(PIN_VIB, on ? HIGH : LOW);
  if (on) tone(PIN_BUZZER, 2000);
  else    noTone(PIN_BUZZER);
}

//band setup and power-on test
void setup() {
  Serial.begin(115200);
  delay(500);

  pinMode(PIN_VIB, OUTPUT);
  pinMode(PIN_BUZZER, OUTPUT);
  pinMode(PIN_BTN, INPUT_PULLUP);   // pressed = LOW

  Wire.begin(PIN_SDA, PIN_SCL);
  dht.setup(PIN_DHT, DHTesp::DHT22);

  imuOK  = imu.begin(0x68);
  bmpOK  = bmp.begin();
  oledOK = oled.begin(SSD1306_SWITCHCAPVCC, 0x3C);

  Serial.println(imuOK  ? "MPU6050 OK" : "MPU6050 NOT found");
  Serial.println(bmpOK  ? "BMP180 OK"  : "BMP180 NOT found");
  Serial.println(oledOK ? "OLED OK"    : "OLED NOT found");

  if (oledOK) {
    oled.clearDisplay();
    oled.setTextSize(1);
    oled.setTextColor(SSD1306_WHITE);
  }

  if (bmpOK) surfacePa = bmp.readPressure();   // surface reference = depth 0

  // power-on self test: short beep and LED flash
  setAlarm(true);
  delay(300);
  setAlarm(false);
}

//Read motion, depth and temperature
void loop() {
  float accG = NAN, pa = NAN, depth = 0;

  if (imuOK) {
    sensors_event_t a, g, t;
    imu.getEvent(&a, &g, &t);
    accG = sqrt(a.acceleration.x * a.acceleration.x +
                a.acceleration.y * a.acceleration.y +
                a.acceleration.z * a.acceleration.z) / 9.80665;
  }

  if (bmpOK) {
    pa = bmp.readPressure();
    depth = (pa - surfacePa) / PA_PER_METRE;
    if (depth < 0) depth = 0;
  }

  if (millis() - lastDht > 2000) {          // DHT22: one read every 2 s
    lastDht = millis();
    TempAndHumidity d = dht.getTempAndHumidity();
    if (dht.getStatus() == DHTesp::ERROR_NONE) {
      tempC = d.temperature;
      hum = d.humidity;
    }
  }

//band alarm rules and serial output
  bool sos = (digitalRead(PIN_BTN) == LOW);

  // impact is brief, so latch it for HOLD_MS
  if (!isnan(accG) && accG > FALL_G) impactUntil = millis() + HOLD_MS;
  bool impact = millis() < impactUntil;

  // rule engine (highest priority first)
  bool alarm = true;
  if (sos)                                    status = "SOS PRESSED";
  else if (impact)                            status = "FALL / IMPACT";
  else if (!isnan(tempC) && tempC > HEAT_C)   status = "HEAT WARNING";
  else if (depth > DEPTH_MAX_M)               status = "TOO DEEP";
  else { status = "OK"; alarm = false; }

  setAlarm(alarm);

  Serial.printf("[%s] acc=%.2f g  depth=%.1f m  temp=%.1f C  hum=%.0f %%\n",
                status.c_str(), accG, depth, tempC, hum);

//band OLED display
  if (oledOK) {
    oled.clearDisplay();
    oled.setCursor(0, 0);
    oled.println(status);
    oled.print("Acc:   "); oled.print(accG, 2);  oled.println(" g");
    oled.print("Depth: "); oled.print(depth, 1); oled.println(" m");
    oled.print("Temp:  "); oled.print(tempC, 1); oled.println(" C");
    oled.print("Hum:   "); oled.print(hum, 0);   oled.println(" %");
    oled.display();
  }

  delay(200);
}
