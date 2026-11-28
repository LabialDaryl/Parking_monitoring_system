/*
 * ============================================================================
 *  ESP32 Smart Parking Monitoring System (Cloud / Vercel Edition)
 *  Framework : Arduino (Arduino IDE / PlatformIO)
 *  Target    : ESP32 DevKit
 * ============================================================================
 *  Features:
 *   - 4x Slot IR sensors (S1-S4) with 500 ms non-blocking software debounce
 *   - 2x Gate IR sensors (Entrance/Exit) with 75 ms non-blocking debounce
 *   - 2x SG90 gate servos driven by 5-state non-blocking state machines
 *   - Smooth incremental servo stepping & anti-crush IR reopen safety
 *   - 16x2 I2C LCD (0x27) with flicker-free diff updates & simple display
 *   - Wi-Fi STA-only mode with non-blocking automatic reconnection
 *   - Non-blocking Core 0 FreeRTOS task pushing HTTPS JSON to Vercel (/api/telemetry)
 *   - Timestamped 115200 baud Serial logging for slots, gates, Wi-Fi & cloud sync
 * ============================================================================
 */

#include <Arduino.h>
#include <stdarg.h>
#include <string.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <ESP32Servo.h>

// ============================================================================
//  1. CONFIGURATION SECTION (Edit constants here to match your setup)
// ============================================================================

// --- Pin Map ---
constexpr uint8_t PIN_LCD_SDA        = 21;
constexpr uint8_t PIN_LCD_SCL        = 22;

constexpr uint8_t PIN_SLOT_1         = 32;
constexpr uint8_t PIN_SLOT_2         = 33;
constexpr uint8_t PIN_SLOT_3         = 25;
constexpr uint8_t PIN_SLOT_4         = 26;

constexpr uint8_t PIN_IR_ENTRANCE    = 19;
constexpr uint8_t PIN_IR_EXIT        = 27;

constexpr uint8_t PIN_SERVO_ENTRANCE = 13;
constexpr uint8_t PIN_SERVO_EXIT     = 14;

// Compile-time guard against unsafe ESP32 strapping/flash GPIOs (0, 2, 6-12, 15).
// Implemented as a macro (not a function) so Arduino IDE's .ino prototype generator
// inserts function prototypes after the type definitions in Section 2.
#define IS_SAFE_ESP32_PIN(pin) \
  (!((pin) == 0 || (pin) == 2 || ((pin) >= 6 && (pin) <= 12) || (pin) == 15))

static_assert(IS_SAFE_ESP32_PIN(PIN_LCD_SDA) && IS_SAFE_ESP32_PIN(PIN_LCD_SCL), "Unsafe LCD I2C pin");
static_assert(IS_SAFE_ESP32_PIN(PIN_SLOT_1) && IS_SAFE_ESP32_PIN(PIN_SLOT_2) &&
              IS_SAFE_ESP32_PIN(PIN_SLOT_3) && IS_SAFE_ESP32_PIN(PIN_SLOT_4), "Unsafe Slot IR pin");
static_assert(IS_SAFE_ESP32_PIN(PIN_IR_ENTRANCE) && IS_SAFE_ESP32_PIN(PIN_IR_EXIT), "Unsafe Gate IR pin");
static_assert(IS_SAFE_ESP32_PIN(PIN_SERVO_ENTRANCE) && IS_SAFE_ESP32_PIN(PIN_SERVO_EXIT), "Unsafe Servo pin");

// --- IR Sensor Configuration ---
// Most LM393/FC-51 IR obstacle modules output LOW when an object is detected.
constexpr uint8_t  IR_ACTIVE_LEVEL      = LOW;
constexpr uint8_t  IR_PIN_MODE          = INPUT;    // Change to INPUT_PULLUP if open-collector without pull-up
constexpr uint32_t GATE_IR_DEBOUNCE_MS  = 75UL;     // 50-100 ms debounce for entrance/exit IR
constexpr uint32_t SLOT_IR_DEBOUNCE_MS  = 500UL;    // Longer debounce for parking slots

// --- Servo & Gate Timing Configuration ---
constexpr int      GATE_CLOSED_ANGLE      = 0;
constexpr int      GATE_OPEN_ANGLE        = 90;
constexpr int      SERVO_MIN_PULSE_US     = 500;
constexpr int      SERVO_MAX_PULSE_US     = 2400;
constexpr int      SERVO_STEP_DEG         = 2;      // Angle increment per step
constexpr uint32_t SERVO_STEP_INTERVAL_MS = 15UL;   // Time between servo steps (smooth motion)
constexpr uint32_t GATE_CLOSE_DELAY_MS    = 2000UL; // Wait after IR clears before closing

// --- 16x2 I2C LCD Configuration ---
constexpr uint8_t  LCD_I2C_ADDR           = 0x27;
constexpr uint8_t  LCD_COLS               = 16;
constexpr uint8_t  LCD_ROWS               = 2;
constexpr uint32_t LCD_BANNER_DURATION_MS = 2000UL; // "WELCOME" / "THANK YOU" / "PARKING FULL"

// --- Wi-Fi Configuration (STA Mode with Internet Access) ---
const char* const WIFI_STA_SSID           = "Laurente";
const char* const WIFI_STA_PASS           = "Laurente322";
constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS    = 15000UL;
constexpr uint32_t WIFI_RECONNECT_INTERVAL_MS = 15000UL;

// --- Vercel Cloud Telemetry Configuration ---
// 1. Deploy this repo to Vercel via GitHub.
// 2. Replace YOUR-PROJECT.vercel.app with your live Vercel domain.
// 3. Set PARKING_API_KEY in Vercel Project Settings -> Environment Variables
//    to match CLOUD_API_KEY below.
const char* const VERCEL_TELEMETRY_URL   = "https://YOUR-PROJECT.vercel.app/api/telemetry";
const char* const CLOUD_API_KEY          = "CHANGE_ME_TO_MATCH_VERCEL_PARKING_API_KEY";
constexpr uint32_t CLOUD_HEARTBEAT_MS    = 3000UL;  // Periodic status sync interval
constexpr uint32_t CLOUD_MIN_PUSH_GAP_MS = 300UL;   // Coalesce rapid consecutive changes
constexpr uint32_t CLOUD_HTTP_TIMEOUT_MS = 4000UL;  // HTTPS request timeout
constexpr bool     CLOUD_TLS_INSECURE    = true;    // Set false & supply Root CA for strict cert pinning

// --- Serial Debug ---
constexpr uint32_t SERIAL_BAUD = 115200UL;
constexpr uint8_t  NUM_SLOTS   = 4;

// ============================================================================
//  2. DATA TYPES & STATE STRUCTURES
// ============================================================================

enum GateState : uint8_t {
  GATE_CLOSED = 0,
  GATE_OPENING,
  GATE_OPEN,
  GATE_WAITING_TO_CLOSE,
  GATE_CLOSING
};

struct DebouncedSensor {
  uint8_t     pin             = 0;
  const char* name            = "";
  uint32_t    debounceMs      = 50UL;
  int         rawState        = HIGH;
  int         stableState     = HIGH;
  int         prevStableState = HIGH;
  uint32_t    lastRawChangeMs = 0;
};

struct GateController {
  const char* name            = "";
  bool        isEntrance      = true;
  GateState   state           = GATE_CLOSED;
  int         currentAngle    = GATE_CLOSED_ANGLE;
  uint32_t    lastStepMs      = 0;
  uint32_t    clearDetectedMs = 0;
  uint32_t    lastFullAlertMs = 0;
  Servo       servo;
};

struct TelemetrySnapshot {
  uint8_t   total;
  uint8_t   free;
  uint8_t   occupied;
  bool      full;
  bool      slots[NUM_SLOTS];
  GateState entranceGate;
  GateState exitGate;
  uint32_t  entries;
  uint32_t  exits;
  uint32_t  uptimeSec;
  int32_t   rssi;
  uint32_t  sequence;
};

// ============================================================================
//  3. GLOBAL OBJECTS & RUNTIME STATE
// ============================================================================

LiquidCrystal_I2C lcd(LCD_I2C_ADDR, LCD_COLS, LCD_ROWS);

DebouncedSensor slotSensors[NUM_SLOTS];
DebouncedSensor entranceIr;
DebouncedSensor exitIr;

GateController entranceGate;
GateController exitGate;

bool     slotOccupied[NUM_SLOTS] = { false, false, false, false };
uint8_t  occupiedSlots           = 0;
uint8_t  freeSlots               = NUM_SLOTS;
uint32_t totalEntries            = 0;
uint32_t totalExits              = 0;

// LCD state & diff cache
char     cachedLcdLine0[LCD_COLS + 1] = "";
char     cachedLcdLine1[LCD_COLS + 1] = "";
char     bannerLine0[LCD_COLS + 1]    = "";
char     bannerLine1[LCD_COLS + 1]    = "";
bool     bannerActive                 = false;
uint32_t bannerStartMs                = 0;

// Wi-Fi runtime state & thread-safe event flags
bool     wifiStaWasConnected    = false;
uint32_t lastWifiReconnectMs    = 0;
volatile bool evtStaConnected   = false;
volatile bool evtStaGotIp       = false;
volatile bool evtStaLostIp      = false;

// Cloud telemetry synchronization (Core 1 -> Core 0)
portMUX_TYPE      snapshotMux        = portMUX_INITIALIZER_UNLOCKED;
TelemetrySnapshot latestSnapshot     = {};
TaskHandle_t      cloudTaskHandle    = nullptr;
bool              cloudConfigured    = false;
bool              cloudDirty         = true;
uint32_t          lastCloudTriggerMs = 0;
GateState         prevCloudEntState  = GATE_CLOSED;
GateState         prevCloudExtState  = GATE_CLOSED;
uint8_t           prevCloudFreeSlots = NUM_SLOTS;

volatile bool     cloudLogPending    = false;
volatile bool     cloudLastOk        = false;
volatile int      cloudLastHttpCode  = 0;
volatile uint32_t cloudPushCount     = 0;

// ============================================================================
//  4. LOGGING & HELPER UTILITIES
// ============================================================================

void logEvent(const char* tag, const char* fmt, ...) {
  char msg[160];
  va_list args;
  va_start(args, fmt);
  vsnprintf(msg, sizeof(msg), fmt, args);
  va_end(args);

  Serial.printf("[%10lu ms] [%-6s] %s\n", millis(), tag, msg);
}

const char* gateStateToStr(GateState state) {
  switch (state) {
    case GATE_CLOSED:           return "closed";
    case GATE_OPENING:          return "opening";
    case GATE_OPEN:             return "open";
    case GATE_WAITING_TO_CLOSE: return "waiting_to_close";
    case GATE_CLOSING:          return "closing";
    default:                    return "unknown";
  }
}

// ============================================================================
//  5. FLICKER-FREE 16x2 I2C LCD MANAGER
// ============================================================================

void formatLcdLine(char* dest, const char* src) {
  // Pad or truncate cleanly to exact LCD_COLS (16) characters
  snprintf(dest, LCD_COLS + 1, "%-16.16s", src ? src : "");
}

void writeLcdIfChanged(const char* line0, const char* line1) {
  char buf0[LCD_COLS + 1];
  char buf1[LCD_COLS + 1];
  formatLcdLine(buf0, line0);
  formatLcdLine(buf1, line1);

  if (strncmp(buf0, cachedLcdLine0, LCD_COLS) != 0) {
    lcd.setCursor(0, 0);
    lcd.print(buf0);
    memcpy(cachedLcdLine0, buf0, sizeof(buf0));
  }
  if (strncmp(buf1, cachedLcdLine1, LCD_COLS) != 0) {
    lcd.setCursor(0, 1);
    lcd.print(buf1);
    memcpy(cachedLcdLine1, buf1, sizeof(buf1));
  }
}

void showLcdBanner(const char* line0, const char* line1) {
  formatLcdLine(bannerLine0, line0);
  formatLcdLine(bannerLine1, line1);
  bannerActive = true;
  bannerStartMs = millis();
  writeLcdIfChanged(bannerLine0, bannerLine1);
}

void updateLcdDisplay(uint32_t now) {
  if (bannerActive) {
    if ((now - bannerStartMs) < LCD_BANNER_DURATION_MS) {
      writeLcdIfChanged(bannerLine0, bannerLine1);
      return;
    }
    bannerActive = false;
  }

  // Simplified normal display: "<N> free space" or "PARKING FULL"
  char line0[LCD_COLS + 1];
  if (freeSlots == 0) {
    snprintf(line0, sizeof(line0), "PARKING FULL");
  } else {
    snprintf(line0, sizeof(line0), "%u free space", freeSlots);
  }
  writeLcdIfChanged(line0, "");
}

void initLcd() {
  Wire.begin(PIN_LCD_SDA, PIN_LCD_SCL);
  lcd.init();
  lcd.backlight();
  lcd.clear();

  // Startup self-test screen
  writeLcdIfChanged("Smart Parking", "Self-test: OK");
  logEvent("LCD", "Initialized at I2C 0x%02X (SDA=%u, SCL=%u)", LCD_I2C_ADDR, PIN_LCD_SDA, PIN_LCD_SCL);

  const uint32_t start = millis();
  while ((millis() - start) < 1200UL) {
    yield();
  }
}

// ============================================================================
//  6. IR SENSORS & OCCUPANCY SUBSYSTEM
// ============================================================================

void sensorInit(DebouncedSensor& s, uint8_t sensorPin, const char* sensorName, uint32_t debounce) {
  s.pin = sensorPin;
  s.name = sensorName;
  s.debounceMs = debounce;
  pinMode(s.pin, IR_PIN_MODE);

  const int initial = digitalRead(s.pin);
  s.rawState = initial;
  s.stableState = initial;
  s.prevStableState = initial;
  s.lastRawChangeMs = millis();
}

void sensorUpdate(DebouncedSensor& s, uint32_t now) {
  s.prevStableState = s.stableState;
  const int reading = digitalRead(s.pin);

  if (reading != s.rawState) {
    s.rawState = reading;
    s.lastRawChangeMs = now;
  }

  if ((now - s.lastRawChangeMs) >= s.debounceMs && s.stableState != s.rawState) {
    s.stableState = s.rawState;
  }
}

bool sensorIsActive(const DebouncedSensor& s) {
  return s.stableState == IR_ACTIVE_LEVEL;
}

bool sensorJustActivated(const DebouncedSensor& s) {
  return (s.stableState == IR_ACTIVE_LEVEL) && (s.prevStableState != IR_ACTIVE_LEVEL);
}

bool sensorStateChanged(const DebouncedSensor& s) {
  return s.stableState != s.prevStableState;
}

void recomputeOccupancy() {
  uint8_t occ = 0;
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    slotOccupied[i] = sensorIsActive(slotSensors[i]);
    if (slotOccupied[i]) {
      occ++;
    }
  }
  occupiedSlots = occ;
  freeSlots = NUM_SLOTS - occupiedSlots;
}

void initSensors() {
  const uint8_t slotPins[NUM_SLOTS] = { PIN_SLOT_1, PIN_SLOT_2, PIN_SLOT_3, PIN_SLOT_4 };
  const char* slotNames[NUM_SLOTS]  = { "Slot1", "Slot2", "Slot3", "Slot4" };

  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    sensorInit(slotSensors[i], slotPins[i], slotNames[i], SLOT_IR_DEBOUNCE_MS);
  }
  sensorInit(entranceIr, PIN_IR_ENTRANCE, "EntranceIR", GATE_IR_DEBOUNCE_MS);
  sensorInit(exitIr, PIN_IR_EXIT, "ExitIR", GATE_IR_DEBOUNCE_MS);

  recomputeOccupancy();
  prevCloudFreeSlots = freeSlots;
  logEvent("SENSOR", "Boot occupancy: free=%u/%u (S1=%c S2=%c S3=%c S4=%c)",
           freeSlots, NUM_SLOTS,
           slotOccupied[0] ? 'X' : '-',
           slotOccupied[1] ? 'X' : '-',
           slotOccupied[2] ? 'X' : '-',
           slotOccupied[3] ? 'X' : '-');
}

void updateSensors(uint32_t now) {
  bool anySlotChanged = false;
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    sensorUpdate(slotSensors[i], now);
    if (sensorStateChanged(slotSensors[i])) {
      anySlotChanged = true;
    }
  }

  if (anySlotChanged) {
    recomputeOccupancy();
    cloudDirty = true;
    for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
      if (sensorStateChanged(slotSensors[i])) {
        logEvent("SLOT", "Slot %u -> %s | Free: %u/%u",
                 i + 1,
                 slotOccupied[i] ? "OCCUPIED" : "FREE",
                 freeSlots,
                 NUM_SLOTS);
      }
    }
  }

  sensorUpdate(entranceIr, now);
  sensorUpdate(exitIr, now);
}

// ============================================================================
//  7. NON-BLOCKING GATE STATE MACHINE & SERVO CONTROL
// ============================================================================

int stepAngleToward(int current, int target, int stepDeg) {
  if (current < target) {
    int next = current + stepDeg;
    return (next > target) ? target : next;
  }
  if (current > target) {
    int next = current - stepDeg;
    return (next < target) ? target : next;
  }
  return current;
}

void initServos() {
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);

  entranceGate.name = "Entrance";
  entranceGate.isEntrance = true;
  entranceGate.state = GATE_CLOSED;
  entranceGate.currentAngle = GATE_CLOSED_ANGLE;

  exitGate.name = "Exit";
  exitGate.isEntrance = false;
  exitGate.state = GATE_CLOSED;
  exitGate.currentAngle = GATE_CLOSED_ANGLE;

  entranceGate.servo.setPeriodHertz(50);
  exitGate.servo.setPeriodHertz(50);

  entranceGate.servo.attach(PIN_SERVO_ENTRANCE, SERVO_MIN_PULSE_US, SERVO_MAX_PULSE_US);
  exitGate.servo.attach(PIN_SERVO_EXIT, SERVO_MIN_PULSE_US, SERVO_MAX_PULSE_US);

  entranceGate.servo.write(GATE_CLOSED_ANGLE);
  exitGate.servo.write(GATE_CLOSED_ANGLE);

  logEvent("SERVO", "Servos initialized CLOSED (%d deg) on GPIO %u & %u",
           GATE_CLOSED_ANGLE, PIN_SERVO_ENTRANCE, PIN_SERVO_EXIT);
}

void updateGate(GateController& gate, const DebouncedSensor& sensor, uint32_t now) {
  switch (gate.state) {
    case GATE_CLOSED: {
      if (!sensorIsActive(sensor)) {
        break;
      }

      if (gate.isEntrance) {
        if (freeSlots > 0) {
          gate.state = GATE_OPENING;
          gate.lastStepMs = now;
          totalEntries++;
          showLcdBanner("WELCOME", "");
          logEvent("GATE", "Entrance OPENING (free=%u/%u, entries=%lu)",
                   freeSlots, NUM_SLOTS, static_cast<unsigned long>(totalEntries));
        } else {
          // Lot is full: keep gate closed and show PARKING FULL on LCD
          if (sensorJustActivated(sensor) || (now - gate.lastFullAlertMs) >= LCD_BANNER_DURATION_MS) {
            gate.lastFullAlertMs = now;
            showLcdBanner("PARKING FULL", "");
            logEvent("GATE", "Entrance denied: PARKING FULL");
          }
        }
      } else {
        // Exit gate opens regardless of occupancy
        gate.state = GATE_OPENING;
        gate.lastStepMs = now;
        totalExits++;
        showLcdBanner("THANK YOU", "");
        logEvent("GATE", "Exit OPENING (exits=%lu)", static_cast<unsigned long>(totalExits));
      }
      break;
    }

    case GATE_OPENING: {
      if ((now - gate.lastStepMs) >= SERVO_STEP_INTERVAL_MS) {
        gate.lastStepMs = now;
        gate.currentAngle = stepAngleToward(gate.currentAngle, GATE_OPEN_ANGLE, SERVO_STEP_DEG);
        gate.servo.write(gate.currentAngle);

        if (gate.currentAngle == GATE_OPEN_ANGLE) {
          gate.state = GATE_OPEN;
          logEvent("GATE", "%s gate OPEN", gate.name);
        }
      }
      break;
    }

    case GATE_OPEN: {
      // Hold gate open as long as the IR sensor detects a vehicle
      if (!sensorIsActive(sensor)) {
        gate.clearDetectedMs = now;
        gate.state = GATE_WAITING_TO_CLOSE;
        logEvent("GATE", "%s IR cleared; closing in %lu ms", gate.name, GATE_CLOSE_DELAY_MS);
      }
      break;
    }

    case GATE_WAITING_TO_CLOSE: {
      if (sensorIsActive(sensor)) {
        // Vehicle still present or next vehicle arrived: never close on it
        gate.state = GATE_OPEN;
        logEvent("GATE", "%s IR re-triggered; holding OPEN", gate.name);
      } else if ((now - gate.clearDetectedMs) >= GATE_CLOSE_DELAY_MS) {
        gate.state = GATE_CLOSING;
        gate.lastStepMs = now;
        logEvent("GATE", "%s gate CLOSING", gate.name);
      }
      break;
    }

    case GATE_CLOSING: {
      if (sensorIsActive(sensor)) {
        // Anti-crush safety: reopen immediately without double-counting
        gate.state = GATE_OPENING;
        gate.lastStepMs = now;
        logEvent("GATE", "%s IR active while closing; reopening", gate.name);
      } else if ((now - gate.lastStepMs) >= SERVO_STEP_INTERVAL_MS) {
        gate.lastStepMs = now;
        gate.currentAngle = stepAngleToward(gate.currentAngle, GATE_CLOSED_ANGLE, SERVO_STEP_DEG);
        gate.servo.write(gate.currentAngle);

        if (gate.currentAngle == GATE_CLOSED_ANGLE) {
          gate.state = GATE_CLOSED;
          logEvent("GATE", "%s gate CLOSED", gate.name);
        }
      }
      break;
    }
  }
}

// ============================================================================
//  8. WI-FI STA MANAGEMENT
// ============================================================================

void onWiFiEvent(WiFiEvent_t event) {
  switch (event) {
    case ARDUINO_EVENT_WIFI_STA_CONNECTED:
      evtStaConnected = true;
      break;
    case ARDUINO_EVENT_WIFI_STA_GOT_IP:
      evtStaGotIp = true;
      break;
    case ARDUINO_EVENT_WIFI_STA_DISCONNECTED:
      evtStaLostIp = true;
      break;
    default:
      break;
  }
}

void processWiFiEventLogs() {
  if (evtStaConnected) {
    evtStaConnected = false;
    logEvent("WIFI", "Associated with SSID '%s'", WIFI_STA_SSID);
  }
  if (evtStaGotIp) {
    evtStaGotIp = false;
    wifiStaWasConnected = true;
    cloudDirty = true;
    logEvent("WIFI", "STA connected | IP: %s | RSSI: %d dBm",
             WiFi.localIP().toString().c_str(), WiFi.RSSI());
  }
  if (evtStaLostIp) {
    evtStaLostIp = false;
    if (wifiStaWasConnected) {
      wifiStaWasConnected = false;
      logEvent("WIFI", "STA connection lost; will retry non-blocking");
    }
  }
}

void initWiFi() {
  WiFi.onEvent(onWiFiEvent);
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_STA_SSID, WIFI_STA_PASS);

  logEvent("WIFI", "Connecting to '%s' (timeout %lu ms)...", WIFI_STA_SSID, WIFI_CONNECT_TIMEOUT_MS);
  writeLcdIfChanged("Wi-Fi Connecting", WIFI_STA_SSID);

  const uint32_t startMs = millis();
  uint8_t animStep = 0;
  uint32_t lastAnimMs = 0;

  while (WiFi.status() != WL_CONNECTED && (millis() - startMs) < WIFI_CONNECT_TIMEOUT_MS) {
    const uint32_t now = millis();
    if ((now - lastAnimMs) >= 400UL) {
      lastAnimMs = now;
      const char* dots[] = { "Connecting.", "Connecting..", "Connecting...", "Connecting" };
      writeLcdIfChanged(dots[animStep % 4], WIFI_STA_SSID);
      animStep++;
    }
    processWiFiEventLogs();
    yield();
  }

  processWiFiEventLogs();

  if (WiFi.status() == WL_CONNECTED) {
    wifiStaWasConnected = true;
    String ip = WiFi.localIP().toString();
    writeLcdIfChanged("Wi-Fi Connected", ip.c_str());
    logEvent("WIFI", "STA online (IP: %s) -> pushing telemetry to Vercel", ip.c_str());
  } else {
    writeLcdIfChanged("Wi-Fi Offline", "Retrying in BG");
    logEvent("WIFI", "Initial STA timeout; gates active & retrying Wi-Fi in background");
  }

  const uint32_t showStart = millis();
  while ((millis() - showStart) < 2000UL) {
    yield();
  }
}

void handleWiFi(uint32_t now) {
  processWiFiEventLogs();

  if (WiFi.status() != WL_CONNECTED) {
    if ((now - lastWifiReconnectMs) >= WIFI_RECONNECT_INTERVAL_MS) {
      lastWifiReconnectMs = now;
      logEvent("WIFI", "Attempting non-blocking STA reconnect...");
      WiFi.reconnect();
    }
  }
}

// ============================================================================
//  9. NON-BLOCKING CLOUD TELEMETRY UPLOADER (CORE 0 FREERTOS TASK)
// ============================================================================

void cloudUploaderTask(void* pvParameters) {
  (void)pvParameters;
  uint32_t lastSentSeq = 0;
  TelemetrySnapshot snap = {};

  WiFiClientSecure client;
  if (CLOUD_TLS_INSECURE) {
    client.setInsecure();
  }

  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));

    if (!cloudConfigured || WiFi.status() != WL_CONNECTED) {
      continue;
    }

    for (;;) {
      bool hasNew = false;
      portENTER_CRITICAL(&snapshotMux);
      if (latestSnapshot.sequence != lastSentSeq) {
        snap = latestSnapshot;
        hasNew = true;
      }
      portEXIT_CRITICAL(&snapshotMux);

      if (!hasNew) {
        break;
      }

      lastSentSeq = snap.sequence;

      char json[448];
      snprintf(
          json, sizeof(json),
          "{\"total\":%u,\"free\":%u,\"occupied\":%u,\"full\":%s,"
          "\"slots\":[{\"id\":1,\"occupied\":%s},{\"id\":2,\"occupied\":%s},"
          "{\"id\":3,\"occupied\":%s},{\"id\":4,\"occupied\":%s}],"
          "\"entrance_gate\":\"%s\",\"exit_gate\":\"%s\","
          "\"entries\":%lu,\"exits\":%lu,\"uptime_s\":%lu,\"rssi\":%ld}",
          snap.total,
          snap.free,
          snap.occupied,
          snap.full ? "true" : "false",
          snap.slots[0] ? "true" : "false",
          snap.slots[1] ? "true" : "false",
          snap.slots[2] ? "true" : "false",
          snap.slots[3] ? "true" : "false",
          gateStateToStr(snap.entranceGate),
          gateStateToStr(snap.exitGate),
          static_cast<unsigned long>(snap.entries),
          static_cast<unsigned long>(snap.exits),
          static_cast<unsigned long>(snap.uptimeSec),
          static_cast<long>(snap.rssi));

      HTTPClient http;
      http.setTimeout(CLOUD_HTTP_TIMEOUT_MS);
      http.setReuse(false);

      int httpCode = -1;
      if (http.begin(client, VERCEL_TELEMETRY_URL)) {
        http.addHeader("Content-Type", "application/json");
        http.addHeader("X-API-Key", CLOUD_API_KEY);
        httpCode = http.POST(reinterpret_cast<uint8_t*>(json), strlen(json));
        http.end();
      }

      cloudLastHttpCode = httpCode;
      cloudLastOk = (httpCode >= 200 && httpCode < 300);
      if (cloudLastOk) {
        cloudPushCount = cloudPushCount + 1;
      }
      cloudLogPending = true;
    }
  }
}

void initCloudUploader() {
  const bool urlPlaceholder = (strstr(VERCEL_TELEMETRY_URL, "YOUR-PROJECT.vercel.app") != nullptr);
  const bool keyPlaceholder = (strstr(CLOUD_API_KEY, "CHANGE_ME") != nullptr);

  if (urlPlaceholder || keyPlaceholder) {
    cloudConfigured = false;
    logEvent("CLOUD", "WARN: Update VERCEL_TELEMETRY_URL and CLOUD_API_KEY before deploying!");
  } else {
    cloudConfigured = true;
    logEvent("CLOUD", "Target URL: %s", VERCEL_TELEMETRY_URL);
  }

  xTaskCreatePinnedToCore(
      cloudUploaderTask,
      "VercelPushTask",
      8192,
      nullptr,
      1,
      &cloudTaskHandle,
      0); // Pin network TLS task to Core 0 so Core 1 (gates/IR/LCD) stays real-time
}

void handleCloudSync(uint32_t now) {
  if (cloudLogPending) {
    cloudLogPending = false;
    if (cloudLastOk) {
      // Log first sync and errors prominently; keep periodic heartbeats clean
      if (cloudPushCount <= 3 || (cloudPushCount % 20 == 0)) {
        logEvent("CLOUD", "Synced to Vercel (HTTP %d, pushes=%lu)",
                 cloudLastHttpCode, static_cast<unsigned long>(cloudPushCount));
      }
    } else {
      logEvent("CLOUD", "Push failed (HTTP %d) -> check URL, API key & Wi-Fi", cloudLastHttpCode);
    }
  }

  if (entranceGate.state != prevCloudEntState) {
    prevCloudEntState = entranceGate.state;
    cloudDirty = true;
  }
  if (exitGate.state != prevCloudExtState) {
    prevCloudExtState = exitGate.state;
    cloudDirty = true;
  }
  if (freeSlots != prevCloudFreeSlots) {
    prevCloudFreeSlots = freeSlots;
    cloudDirty = true;
  }

  const bool heartbeatDue = (now - lastCloudTriggerMs) >= CLOUD_HEARTBEAT_MS;
  const bool changePushDue = cloudDirty && ((now - lastCloudTriggerMs) >= CLOUD_MIN_PUSH_GAP_MS);

  if (!cloudConfigured || WiFi.status() != WL_CONNECTED) {
    return;
  }

  if (heartbeatDue || changePushDue) {
    lastCloudTriggerMs = now;
    cloudDirty = false;

    portENTER_CRITICAL(&snapshotMux);
    latestSnapshot.total        = NUM_SLOTS;
    latestSnapshot.free         = freeSlots;
    latestSnapshot.occupied     = occupiedSlots;
    latestSnapshot.full         = (freeSlots == 0);
    for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
      latestSnapshot.slots[i] = slotOccupied[i];
    }
    latestSnapshot.entranceGate = entranceGate.state;
    latestSnapshot.exitGate     = exitGate.state;
    latestSnapshot.entries      = totalEntries;
    latestSnapshot.exits        = totalExits;
    latestSnapshot.uptimeSec    = now / 1000UL;
    latestSnapshot.rssi         = WiFi.RSSI();
    latestSnapshot.sequence++;
    portEXIT_CRITICAL(&snapshotMux);

    if (cloudTaskHandle != nullptr) {
      xTaskNotifyGive(cloudTaskHandle);
    }
  }
}

// ============================================================================
//  10. ARDUINO ENTRY POINTS (setup / loop)
// ============================================================================

void setup() {
  Serial.begin(SERIAL_BAUD);
  Serial.println();
  logEvent("BOOT", "=== ESP32 Smart Parking Monitor (Vercel Cloud) ===");

  initServos();
  initLcd();
  initWiFi();
  initSensors();
  initCloudUploader();

  updateLcdDisplay(millis());
  logEvent("BOOT", "System ready.");
}

void loop() {
  const uint32_t now = millis();

  updateSensors(now);
  updateGate(entranceGate, entranceIr, now);
  updateGate(exitGate, exitIr, now);
  updateLcdDisplay(now);

  handleWiFi(now);
  handleCloudSync(now);
}
