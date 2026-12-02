/*
 * ==========================================================================
 *  SMART TABLE HUB — ESP32 Firmware  (3-seat version: 1 shared PIR + 1 sweeping ultrasonic)
 * ==========================================================================
 *  Hardware on this unit:
 *    - HC-SR04 ultrasonic sensor, mounted on an oscillating platform that
 *      sweeps 0° -> 350° -> 0° (NOT a full continuous 360°, so its 4 wires
 *      just twist and untwist each pass — no slip ring needed).
 *    - 1x PIR motion sensor, FIXED on the housing, UNNARROWED (no hood/tube)
 *      so its wide beam covers all seats around the hub at once. Because
 *      there's only one, it can't tell which seat triggered it — it just
 *      says "motion somewhere nearby" for every seat.
 *    - 28BYJ-48 stepper + ULN2003 driver -> drives the ultrasonic sweep.
 *    - WS2812 / NeoPixel LED ring, FIXED on the housing -> visual status indicator.
 *
 *  Why this still works with only 1 PIR:
 *    - The backend only ever tracks whole-table status, not individual
 *      seats, so per-seat motion discrimination was never load-bearing —
 *      only the per-seat ULTRASONIC reading (which really is directional,
 *      thanks to the sweep) needs to know which seat is which.
 *    - The single PIR now just answers "is anyone moving near this table
 *      at all?" and that same shared answer is fed into every seat's
 *      occupancy check below. The ultrasonic sweep still independently
 *      confirms WHICH seat has something in front of it.
 *    - Trade-off vs. 3 PIR: a guest at seat 0 moving around can keep seat 1
 *      "topped up" via the shared motion signal for a bit longer if seat 1
 *      also has a cached close ultrasonic reading (e.g. a bag on that
 *      chair). In practice this only matters right at the DEBOUNCE_MS
 *      window, and the ultrasonic sweep is still the one deciding presence
 *      per seat, so it's a minor, acceptable trade-off for the budget win.
 *
 *  What it does:
 *    1. The ultrasonic sensor continuously sweeps 0->350->0, deliberately
 *       slowed down (see STEP_INTERVAL_MS) — this is a periodic radar-style
 *       refresh, not something that needs to be instant.
 *    2. Every time the sweep passes through one of the 3 SEAT_ANGLES_DEG
 *       windows, that seat's distance reading is refreshed and cached.
 *       Readings taken between windows are ignored for occupancy purposes.
 *    3. Each of the 3 seats is tracked independently:
 *         - To go from EMPTY -> OCCUPIED, that seat needs BOTH the shared
 *           PIR motion signal AND a recent close-distance ultrasonic
 *           reading — this avoids a bag/jacket left on a chair being
 *           mistaken for a guest.
 *         - Once a seat is OCCUPIED, EITHER the shared PIR motion or its
 *           cached ultrasonic reading is enough to keep it marked occupied
 *           — this tolerates the ultrasonic sweep being "away" visiting
 *           another seat, and still catches a guest even between sweep
 *           passes.
 *    4. The table overall is OCCUPIED if any of the 3 seats is occupied,
 *       and only flips to NEEDS_CLEANING once every seat has been empty
 *       for the debounce window (12s) — so 1-of-3 people leaving early
 *       does NOT clear the table.
 *    5. Reports table-level OCCUPIED / VACATED events to the backend over
 *       Wi-Fi (HTTP POST) — the backend currently tracks whole-table status,
 *       not individual seats.
 *    6. Polls the backend every few seconds for what LED color/animation to
 *       show (reflects order status, not just occupancy).
 *
 *  Libraries needed (Arduino IDE -> Library Manager):
 *    - Adafruit NeoPixel
 *    - ArduinoJson
 *    (WiFi.h and HTTPClient.h ship with the ESP32 board package)
 *
 * ==========================================================================
 */

#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <Adafruit_NeoPixel.h>

// --------------------------------------------------------------------------
// CONFIG — multiple WiFi networks (tries in order)
// --------------------------------------------------------------------------
struct WifiCredential {
  const char* ssid;
  const char* password;
};

// Add as many as you want. It will try them one by one.
WifiCredential wifiList[] = {
  { "Restaurant_IoT",     "your_wifi_password" },   // First preference
  { "Your_Phone_Hotspot", "hotspot_password"  },   // Second preference
  // You can add more if needed
};

const int WIFI_COUNT = sizeof(wifiList) / sizeof(wifiList[0]);

const char* BACKEND_HOST  = "192.168.1.50";   // still change this to the correct IP
const int   BACKEND_PORT  = 3000;
const int   TABLE_ID      = 1;

// --------------------------------------------------------------------------
// PIN MAP  (see wiring_diagram.html for the full connection diagram)
// --------------------------------------------------------------------------
#define PIN_TRIG        5      // HC-SR04 TRIG
#define PIN_ECHO        18     // HC-SR04 ECHO (through a voltage divider, see diagram!)

// 1 shared PIR sensor, mounted centrally with a wide (unnarrowed) view of
// the whole table — it can't tell seats apart, only "motion near table".
// GPIO32 / GPIO33 (formerly PIR_SEAT1 / PIR_SEAT2) are now free/unused.
#define PIN_PIR         19     // shared PIR, wide view of all seats

#define PIN_STEPPER_IN1 25     // ULN2003 IN1
#define PIN_STEPPER_IN2 26     // ULN2003 IN2
#define PIN_STEPPER_IN3 27     // ULN2003 IN3
#define PIN_STEPPER_IN4 14     // ULN2003 IN4

#define PIN_LED_RING    4      // WS2812 data in
#define NUM_LEDS        16     // change to match your ring

// --------------------------------------------------------------------------
// SEATS — set this to however many chairs you actually have out (up to 3).
// The single shared PIR covers all of them at once, so this only needs to
// match the ultrasonic sweep angles below. Angles are evenly spaced; edit
// SEAT_ANGLES_DEG directly if your chairs sit at different positions.
// --------------------------------------------------------------------------
const int SEAT_COUNT = 1;
const float SEAT_ANGLES_DEG[SEAT_COUNT] = {0.0};   // single seat at 0°

// --------------------------------------------------------------------------
// TUNABLES
// --------------------------------------------------------------------------
const float OCCUPANCY_DISTANCE_CM = 60.0;
const unsigned long DEBOUNCE_MS   = 12000;
const unsigned long POLL_INTERVAL_MS   = 300;
const unsigned long BACKEND_POLL_MS    = 3000;
const unsigned long STEPPER_STEP_DELAY_US = 1200;

// --- Sweep (small angle for single-seat testing) ---
const long  STEPS_PER_REV        = 4096;
const float SWEEP_MAX_DEGREES    = 40.0;   // << reduced from 350° — only swings a little each side of the seat
const float SENSE_WINDOW_DEGREES = 14.0;
const unsigned long STEP_INTERVAL_MS = 6;

Adafruit_NeoPixel ring(NUM_LEDS, PIN_LED_RING, NEO_GRB + NEO_KHZ800);

// --------------------------------------------------------------------------
// STATE
// --------------------------------------------------------------------------
enum TableState { AVAILABLE, OCCUPIED, NEEDS_CLEANING };
TableState currentState = AVAILABLE;

// Per-seat occupancy tracking
bool seatOccupied[SEAT_COUNT]            = {false};
bool seatUltrasonicPresent[SEAT_COUNT]   = {false};
unsigned long seatEmptySince[SEAT_COUNT] = {0};

unsigned long lastSensorPoll  = 0;
unsigned long lastBackendPoll = 0;

// LED animation state, driven by backend's /led-state response
String ledMode = "GREEN"; // GREEN | BLUE | YELLOW_BLINK | YELLOW_SOLID | RED
unsigned long lastBlinkToggle = 0;
bool blinkOn = true;

// Stepper sequence (half-step, smoother + more torque than full-step)
const int stepSeq[8][4] = {
  {1,0,0,0}, {1,1,0,0}, {0,1,0,0}, {0,1,1,0},
  {0,0,1,0}, {0,0,1,1}, {0,0,0,1}, {1,0,0,1}
};
int stepIndex = 0;

// Sweep state: stepPosition runs 0 .. sweepMaxSteps (representing 0°..350°)
// and reverses direction at BOTH ends — never a full unbroken 360° turn.
long stepPosition   = 0;
int  stepDirection  = 1;      // +1 = sweeping forward, -1 = sweeping back
long sweepMaxSteps    = 0;    // computed in setup() from SWEEP_MAX_DEGREES
long senseWindowSteps = 0;    // computed in setup() from SENSE_WINDOW_DEGREES

// --------------------------------------------------------------------------
// WIFI / HTTP HELPERS
// --------------------------------------------------------------------------
void connectWiFi() {
  WiFi.mode(WIFI_STA);
  
  for (int i = 0; i < WIFI_COUNT; i++) {
    Serial.printf("Trying WiFi: %s ...\n", wifiList[i].ssid);
    WiFi.begin(wifiList[i].ssid, wifiList[i].password);
    
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {  // wait max 10 seconds
      delay(400);
      Serial.print(".");
    }
    
    if (WiFi.status() == WL_CONNECTED) {
      Serial.println("\nConnected to: " + String(wifiList[i].ssid));
      Serial.println("IP: " + WiFi.localIP().toString());
      return;   // success → exit function
    }
    
    Serial.println("\nFailed. Trying next network...");
    WiFi.disconnect(true);
    delay(500);
  }
  
  Serial.println("Could not connect to any WiFi network!");
}

void ensureWiFi() {
  if (WiFi.status() != WL_CONNECTED) connectWiFi();
}

String backendUrl(const String& path) {
  return "http://" + String(BACKEND_HOST) + ":" + String(BACKEND_PORT) + path;
}

void postOccupancy(bool occupied) {
  ensureWiFi();
  HTTPClient http;
  http.begin(backendUrl("/api/esp32/occupancy"));
  http.addHeader("Content-Type", "application/json");

  StaticJsonDocument<128> doc;
  doc["table_id"] = TABLE_ID;
  doc["occupied"] = occupied;
  String body;
  serializeJson(doc, body);

  int code = http.POST(body);
  Serial.printf("POST occupancy(%d) -> HTTP %d\n", occupied, code);
  http.end();
}

void pollLedState() {
  ensureWiFi();
  HTTPClient http;
  http.begin(backendUrl("/api/esp32/" + String(TABLE_ID) + "/led-state"));
  int code = http.GET();
  if (code == 200) {
    String payload = http.getString();
    StaticJsonDocument<128> doc;
    if (deserializeJson(doc, payload) == DeserializationError::Ok) {
      ledMode = doc["led"].as<String>();
    }
  }
  http.end();
}

// --------------------------------------------------------------------------
// SENSORS
// --------------------------------------------------------------------------
float readDistanceCM() {
  digitalWrite(PIN_TRIG, LOW);  delayMicroseconds(2);
  digitalWrite(PIN_TRIG, HIGH); delayMicroseconds(10);
  digitalWrite(PIN_TRIG, LOW);

  long duration = pulseIn(PIN_ECHO, HIGH, 30000); // 30ms timeout ~ 5m range
  if (duration == 0) return 999.0; // no echo = treat as "nothing there"
  return duration * 0.0343 / 2.0;
}

bool readPIR() {
  // Single shared sensor now — no per-seat pin, so no seatIndex parameter.
  return digitalRead(PIN_PIR) == HIGH;
}

float currentSweepAngleDeg() {
  return (stepPosition / (float)STEPS_PER_REV) * 360.0;
}

// Shortest angular distance between two angles, handling the 0/360 wraparound
float angleDiff(float a, float b) {
  float d = fmod(fabs(a - b), 360.0);
  return d > 180.0 ? 360.0 - d : d;
}

bool sweepFacingSeat(int seatIndex) {
  float diffDeg = angleDiff(currentSweepAngleDeg(), SEAT_ANGLES_DEG[seatIndex]);
  float windowDeg = (senseWindowSteps / (float)STEPS_PER_REV) * 360.0;
  return diffDeg <= windowDeg;
}

// --------------------------------------------------------------------------
// OCCUPANCY — evaluated per seat, then rolled up into the table's status
// --------------------------------------------------------------------------
void evaluateOccupancy() {
  float distance = -1.0;
  bool distanceReadThisPass = false;

  // Single shared PIR — read ONCE per pass, not once per seat, and reuse
  // the same reading for every seat's occupancy check below.
  bool motion = readPIR();

  for (int i = 0; i < SEAT_COUNT; i++) {
    // Refresh this seat's cached ultrasonic reading only while the sweep is
    // actually pointed at it — a neighbouring seat's (or table's) activity
    // can never leak into this seat's reading.
    if (sweepFacingSeat(i)) {
      if (!distanceReadThisPass) {
        distance = readDistanceCM();
        distanceReadThisPass = true;
      }
      seatUltrasonicPresent[i] = distance < OCCUPANCY_DISTANCE_CM;
    }

    bool present;
    if (seatOccupied[i]) {
      // Already seated: the ultrasonic sweep may currently be visiting a
      // different seat, so lean on EITHER signal — the shared PIR motion
      // (always live) or this seat's last cached ultrasonic reading — to
      // avoid falsely clearing a seat just because the sweep is elsewhere.
      present = seatUltrasonicPresent[i] || motion;
    } else {
      // Not yet confirmed: require BOTH, to avoid a bag/jacket on the chair
      // being mistaken for a guest. Note that with only one shared PIR,
      // motion anywhere near the table can help confirm a DIFFERENT seat
      // that also has a genuine close ultrasonic reading — a minor
      // trade-off vs. 3 independent PIRs, and only relevant right at
      // seating time since the ultrasonic reading still has to be real.
      present = seatUltrasonicPresent[i] && motion;
    }

    if (present) {
      seatEmptySince[i] = 0;
      if (!seatOccupied[i]) {
        seatOccupied[i] = true;
        Serial.printf("-> Seat %d OCCUPIED\n", i);
      }
    } else if (seatOccupied[i]) {
      if (seatEmptySince[i] == 0) seatEmptySince[i] = millis();
      if (millis() - seatEmptySince[i] > DEBOUNCE_MS) {
        seatOccupied[i] = false;
        Serial.printf("-> Seat %d VACATED\n", i);
      }
    }
  }

  updateTableState();
}

void updateTableState() {
  bool anyOccupied = false;
  for (int i = 0; i < SEAT_COUNT; i++) {
    if (seatOccupied[i]) { anyOccupied = true; break; }
  }

  if (anyOccupied && currentState == AVAILABLE) {
    currentState = OCCUPIED;
    postOccupancy(true);
    Serial.println("-> TABLE OCCUPIED (at least one seat filled)");
  } else if (!anyOccupied && currentState == OCCUPIED) {
    currentState = NEEDS_CLEANING;
    postOccupancy(false);
    Serial.println("-> TABLE VACATED (all seats empty, needs cleaning)");
  }
  // NOTE: NEEDS_CLEANING -> AVAILABLE is driven by the cashier dashboard's
  // "Mark Cleaned" button, which resets this table's status server-side.
}

// --------------------------------------------------------------------------
// LED RING
// --------------------------------------------------------------------------
uint32_t colorFor(const String& mode) {
  if (mode == "GREEN")        return ring.Color(0, 255, 60);
  if (mode == "BLUE")         return ring.Color(0, 120, 255);
  if (mode == "YELLOW_BLINK") return ring.Color(255, 170, 0);
  if (mode == "YELLOW_SOLID") return ring.Color(255, 170, 0);
  if (mode == "RED")          return ring.Color(255, 40, 20);
  return ring.Color(0, 255, 60);
}

void updateLED() {
  uint32_t color = colorFor(ledMode);
  bool solidOn = true;

  if (ledMode == "YELLOW_BLINK") {
    if (millis() - lastBlinkToggle > 400) {
      blinkOn = !blinkOn;
      lastBlinkToggle = millis();
    }
    solidOn = blinkOn;
  }

  for (int i = 0; i < NUM_LEDS; i++) {
    ring.setPixelColor(i, solidOn ? color : 0);
  }
  ring.show();
}

// --------------------------------------------------------------------------
// STEPPER — sweeps the ultrasonic sensor 0° -> 350° -> 0°, like a radar
// scan, reversing direction at BOTH ends. Never a full continuous 360°
// turn, so the sensor's own 4 wires just twist and untwist each pass —
// no slip ring needed. Deliberately slowed down (STEP_INTERVAL_MS) since
// this is a periodic refresh, not something that needs to be instant —
// the shared PIR gives live, always-on coverage in between passes.
// --------------------------------------------------------------------------
void stepperStep() {
  if (stepDirection > 0) {
    stepIndex = (stepIndex + 1) % 8;
  } else {
    stepIndex = (stepIndex + 7) % 8; // step backwards through the sequence
  }
  digitalWrite(PIN_STEPPER_IN1, stepSeq[stepIndex][0]);
  digitalWrite(PIN_STEPPER_IN2, stepSeq[stepIndex][1]);
  digitalWrite(PIN_STEPPER_IN3, stepSeq[stepIndex][2]);
  digitalWrite(PIN_STEPPER_IN4, stepSeq[stepIndex][3]);
  delayMicroseconds(STEPPER_STEP_DELAY_US);

  stepPosition += stepDirection;
  if (stepPosition >= sweepMaxSteps) {
    stepPosition = sweepMaxSteps;
    stepDirection = -1;      // reached 350°, sweep back toward 0°
  } else if (stepPosition <= 0) {
    stepPosition = 0;
    stepDirection = 1;       // reached 0°, sweep forward toward 350° again
  }
}

// --------------------------------------------------------------------------
// SETUP / LOOP
// --------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  pinMode(PIN_TRIG, OUTPUT);
  pinMode(PIN_ECHO, INPUT);
  pinMode(PIN_PIR, INPUT);

  pinMode(PIN_STEPPER_IN1, OUTPUT);
  pinMode(PIN_STEPPER_IN2, OUTPUT);
  pinMode(PIN_STEPPER_IN3, OUTPUT);
  pinMode(PIN_STEPPER_IN4, OUTPUT);

  ring.begin();
  ring.setBrightness(90);
  ring.show();

  // Convert the configured degrees into stepper half-steps
  sweepMaxSteps    = (long)((SWEEP_MAX_DEGREES / 360.0) * STEPS_PER_REV);
  senseWindowSteps = (long)((SENSE_WINDOW_DEGREES / 360.0) * STEPS_PER_REV);

  connectWiFi();

  // On boot, tell the backend our starting state so its dashboard doesn't
  // show a stale status if this unit just rebooted.
  postOccupancy(false);
}

void loop() {
  unsigned long now = millis();

  if (now - lastSensorPoll >= POLL_INTERVAL_MS) {
    lastSensorPoll = now;
    evaluateOccupancy();
  }

  if (now - lastBackendPoll >= BACKEND_POLL_MS) {
    lastBackendPoll = now;
    pollLedState();
  }

  updateLED();

  // The sweep runs continuously and always — with 3 seats to cover, it
  // needs to keep circulating, unlike the old single-seat "park once found"
  // behaviour. It's slowed down (STEP_INTERVAL_MS) specifically so this
  // isn't wasteful; the shared PIR is what gives instant, live coverage
  // in between passes.
  static unsigned long lastStep = 0;
  if (now - lastStep > STEP_INTERVAL_MS) {
    lastStep = now;
    stepperStep();
  }
}
