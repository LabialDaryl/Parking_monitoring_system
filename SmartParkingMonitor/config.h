// ============================================================================
//  config.h — pins, timings and feature switches. NO SECRETS HERE
//  (credentials live in secrets.h / NVS). Pure C++: no Arduino includes, so the
//  pure-logic modules that use it can be unit-tested on a PC.
// ============================================================================
#pragma once
#include <stdint.h>

#define FW_VERSION "2.0.0"

// --- Lot size -------------------------------------------------------------
// Change NUM_SLOTS and SLOT_PINS together; everything else follows.
constexpr uint8_t MAX_SLOTS = 16;
constexpr uint8_t NUM_SLOTS = 4;
static_assert(NUM_SLOTS >= 1 && NUM_SLOTS <= MAX_SLOTS, "NUM_SLOTS out of range");

// --- Pin map --------------------------------------------------------------
constexpr uint8_t PIN_LCD_SDA        = 21;
constexpr uint8_t PIN_LCD_SCL        = 22;
constexpr uint8_t SLOT_PINS[NUM_SLOTS] = { 32, 33, 25, 26 };
constexpr uint8_t PIN_IR_ENTRANCE    = 19;
constexpr uint8_t PIN_IR_EXIT        = 27;
constexpr uint8_t PIN_SERVO_ENTRANCE = 13;
constexpr uint8_t PIN_SERVO_EXIT     = 14;
constexpr uint8_t PIN_CONFIG_BUTTON  = 4;   // hold LOW (to GND) at power-on -> setup portal

// Reject ESP32 strapping / flash pins (0, 2, 5, 6-12, 15).
constexpr bool isSafeEsp32Pin(uint8_t p) {
  return !(p == 0 || p == 2 || p == 5 || (p >= 6 && p <= 12) || p == 15 || p > 39);
}
constexpr bool allSlotPinsSafe(uint8_t i = 0) {
  return i >= NUM_SLOTS ? true : (isSafeEsp32Pin(SLOT_PINS[i]) && allSlotPinsSafe(i + 1));
}
static_assert(isSafeEsp32Pin(PIN_LCD_SDA) && isSafeEsp32Pin(PIN_LCD_SCL), "Unsafe LCD pin");
static_assert(allSlotPinsSafe(), "Unsafe slot IR pin");
static_assert(isSafeEsp32Pin(PIN_IR_ENTRANCE) && isSafeEsp32Pin(PIN_IR_EXIT), "Unsafe gate IR pin");
static_assert(isSafeEsp32Pin(PIN_SERVO_ENTRANCE) && isSafeEsp32Pin(PIN_SERVO_EXIT), "Unsafe servo pin");
static_assert(isSafeEsp32Pin(PIN_CONFIG_BUTTON), "Unsafe config button pin");

// --- IR sensors -----------------------------------------------------------
// Most LM393/FC-51 modules pull OUT LOW when an object is detected.
constexpr int      IR_ACTIVE_LEVEL      = 0;      // 0 = LOW, 1 = HIGH
constexpr bool     IR_USE_PULLUP        = false;  // true for open-collector modules without pull-up
constexpr uint32_t GATE_IR_DEBOUNCE_MS  = 75;
constexpr uint32_t SLOT_IR_DEBOUNCE_MS  = 500;

// --- Gates ----------------------------------------------------------------
constexpr int      ENTRANCE_CLOSED_ANGLE  = 0;
constexpr int      ENTRANCE_OPEN_ANGLE    = 90;
constexpr int      EXIT_CLOSED_ANGLE      = 0;
constexpr int      EXIT_OPEN_ANGLE        = 90;
constexpr int      SERVO_MIN_PULSE_US     = 500;
constexpr int      SERVO_MAX_PULSE_US     = 2400;
constexpr int      SERVO_STEP_DEG         = 2;
constexpr uint32_t SERVO_STEP_INTERVAL_MS = 15;
constexpr uint32_t GATE_CLOSE_DELAY_MS    = 2000;   // wait after beam clears before closing
constexpr uint32_t MIN_PASSAGE_MS         = 400;    // beam must be blocked this long to count a passage
constexpr uint32_t GATE_BLOCKED_FAULT_MS  = 180000; // beam blocked continuously -> fault report
// Detach servo PWM when a gate is idle (stops SG90 jitter). Enable only after
// checking the boom arm does not sag when unpowered.
constexpr bool     SERVO_DETACH_WHEN_IDLE = false;
constexpr uint32_t SERVO_IDLE_DETACH_MS   = 1000;

// --- Occupancy ------------------------------------------------------------
constexpr uint32_t RESERVATION_TIMEOUT_MS = 90000;  // car admitted but never parked
constexpr uint32_t SLOT_FLAP_WINDOW_MS    = 60000;
constexpr uint8_t  SLOT_FLAP_THRESHOLD    = 10;     // changes per window -> "flapping" fault

// --- LCD ------------------------------------------------------------------
constexpr uint8_t  LCD_ADDR_PRIMARY       = 0x27;
constexpr uint8_t  LCD_ADDR_ALTERNATE     = 0x3F;
constexpr uint8_t  LCD_COLS               = 16;
constexpr uint8_t  LCD_ROWS               = 2;
constexpr uint32_t LCD_BANNER_DURATION_MS = 2000;

// --- Wi-Fi ----------------------------------------------------------------
constexpr uint32_t WIFI_ATTEMPT_TIMEOUT_MS = 15000;
constexpr uint32_t WIFI_BACKOFF_MIN_MS     = 2000;
constexpr uint32_t WIFI_BACKOFF_MAX_MS     = 60000;
constexpr uint8_t  WIFI_DRIVER_RESET_AFTER = 10;    // consecutive failures -> full driver reset
#define TIMEZONE_POSIX "PHT-8"                      // Asia/Manila, UTC+8
#define NTP_SERVER_1   "pool.ntp.org"
#define NTP_SERVER_2   "time.google.com"

// --- Cloud telemetry ------------------------------------------------------
constexpr uint32_t CLOUD_HEARTBEAT_MS      = 60000; // "still alive" push
constexpr uint32_t CLOUD_MIN_PUSH_GAP_MS   = 1000;  // coalesce bursts of changes
constexpr uint32_t CLOUD_CONNECT_TIMEOUT_MS = 5000;
constexpr uint16_t CLOUD_HTTP_TIMEOUT_MS   = 5000;
constexpr uint32_t CLOUD_TLS_HANDSHAKE_S   = 8;
constexpr uint32_t CLOUD_RETRY_MAX_MS      = 30000;
constexpr uint8_t  CLOUD_RESET_CLIENT_AFTER = 3;    // consecutive failures -> new TLS session
constexpr uint32_t CLOUD_TASK_STACK        = 12288;
constexpr uint8_t  EVENT_QUEUE_SIZE        = 32;
constexpr uint8_t  EVENTS_PER_PUSH         = 16;
// Diagnostics only: skip certificate checks. NEVER ship with this true.
constexpr bool     CLOUD_TLS_INSECURE_DEBUG = false;

// --- Persistence / reliability --------------------------------------------
constexpr uint32_t COUNTER_SAVE_INTERVAL_MS = 60000;
constexpr uint32_t WATCHDOG_TIMEOUT_S       = 30;
constexpr uint32_t PORTAL_TIMEOUT_MS        = 600000; // setup portal auto-restarts after 10 min

constexpr uint32_t SERIAL_BAUD = 115200;
