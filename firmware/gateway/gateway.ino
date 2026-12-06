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
