/*
 * ============================================================================
 *  ESP32 Smart Parking Monitor  —  firmware v2 (see config.h FW_VERSION)
 *  Arduino-ESP32 core 2.0.14+ or 3.x  |  Arduino IDE or PlatformIO
 * ============================================================================
 *  Core 1 (this file, loop()):  IR sensors, gate state machines, servos, LCD,
 *                               occupancy + in-transit reservations, counters.
 *  Core 0 (cloud.cpp task):     verified-TLS HTTPS uploads to Vercel.
 *
 *  Module map
 *    config.h           pins, timings, feature switches (no secrets)
 *    secrets.h          first-boot credentials (git-ignored; see secrets.example.h)
 *    debounce.h         software debouncer                         (PC-tested)
 *    gate_logic.*       boom-gate state machine + passage counting (PC-tested)
 *    occupancy.*        slots, reservations, flap detection        (PC-tested)
 *    display.*          16x2 LCD           net.*      Wi-Fi, SNTP, OTA
 *    storage.*          NVS settings/counters      portal.*   setup portal
 *    cloud.*            telemetry task + event queue
 *
 *  Safety: no delay() in loop(); a gate never closes while its beam is
 *  blocked; gates run from the first loop() even with no Wi-Fi.
 * ============================================================================
 */

#include <Arduino.h>
#include <WiFi.h>
#include <ESP32Servo.h>
#include <esp_idf_version.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>

#include "config.h"
#include "applog.h"
#include "debounce.h"
#include "gate_logic.h"
#include "occupancy.h"
#include "storage.h"
#include "display.h"
#include "net.h"
#include "portal.h"
#include "cloud.h"

// ---------------------------------------------------------------------------
//  Runtime state
// ---------------------------------------------------------------------------
DeviceSettings settings;

Debouncer slotDb[NUM_SLOTS];
Debouncer entranceDb;
Debouncer exitDb;

GateLogic entranceGate;
GateLogic exitGate;
Servo     entranceServo;
Servo     exitServo;

Occupancy occupancy;
Counters  counters;
bool      countersDirty = false;

uint32_t  faults = 0;
bool      portalMode = false;
bool      wasOnline = false;

uint32_t  lastPublishMs = 0;
uint32_t  lastSignature = 0;
bool      forcePublish = true;

// ---------------------------------------------------------------------------
//  Helpers
// ---------------------------------------------------------------------------
static inline uint64_t uptimeSeconds() {
  return static_cast<uint64_t>(esp_timer_get_time() / 1000000LL);  // 64-bit: no 49.7-day wrap
}

static inline bool beamActive(const Debouncer& d) { return d.isLevel(IR_ACTIVE_LEVEL); }

static void emit(EventType type, uint8_t detail) {
  Cloud::pushEvent(type, detail, uptimeSeconds(), Net::epochNow());
}

static void setFault(uint8_t bit, bool on) {
  const uint32_t m = faultMask(bit);
  if (on == ((faults & m) != 0)) return;
  if (on) faults |= m; else faults &= ~m;
  emit(on ? EventType::FaultRaised : EventType::FaultCleared, bit);
  logEvent("FAULT", "%s fault bit %u", on ? "RAISED" : "cleared", bit);
}

static void bumpCounter(uint32_t& c) {
  c++;
  countersDirty = true;
}

static void writeServo(Servo& servo, uint8_t pin, int angle) {
  if (!servo.attached()) servo.attach(pin, SERVO_MIN_PULSE_US, SERVO_MAX_PULSE_US);
  servo.write(angle);
}

static void maybeDetach(Servo& servo, const GateLogic& gate, uint32_t now) {
  if (SERVO_DETACH_WHEN_IDLE && servo.attached() && gate.isIdle() &&
      (uint32_t)(now - gate.lastMoveMs()) >= SERVO_IDLE_DETACH_MS) {
    servo.detach();
  }
}

static void configureWatchdog() {
#if ESP_IDF_VERSION_MAJOR >= 5
  esp_task_wdt_config_t cfg = {};
  cfg.timeout_ms = WATCHDOG_TIMEOUT_S * 1000;
  cfg.idle_core_mask = 0;
  cfg.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&cfg) != ESP_OK) esp_task_wdt_init(&cfg);
#else
  esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
#endif
  esp_task_wdt_add(nullptr);  // watch loop()
}

// ---------------------------------------------------------------------------
//  Initialisation (gates and sensors first: they must work without Wi-Fi)
// ---------------------------------------------------------------------------
static void initServos(uint32_t now) {
  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);
  entranceServo.setPeriodHertz(50);
  exitServo.setPeriodHertz(50);

  GateConfig ec;
  ec.closedAngle = ENTRANCE_CLOSED_ANGLE;  ec.openAngle = ENTRANCE_OPEN_ANGLE;
  ec.stepDeg = SERVO_STEP_DEG;             ec.stepIntervalMs = SERVO_STEP_INTERVAL_MS;
  ec.closeDelayMs = GATE_CLOSE_DELAY_MS;   ec.minPassageMs = MIN_PASSAGE_MS;
  ec.blockedFaultMs = GATE_BLOCKED_FAULT_MS;
  GateConfig xc = ec;
  xc.closedAngle = EXIT_CLOSED_ANGLE;      xc.openAngle = EXIT_OPEN_ANGLE;

  entranceGate.begin(ec, now);
  exitGate.begin(xc, now);
  writeServo(entranceServo, PIN_SERVO_ENTRANCE, ENTRANCE_CLOSED_ANGLE);
  writeServo(exitServo, PIN_SERVO_EXIT, EXIT_CLOSED_ANGLE);
  logEvent("SERVO", "Gates CLOSED on GPIO %u (entrance) and %u (exit)", PIN_SERVO_ENTRANCE, PIN_SERVO_EXIT);
}

static void initSensors(uint32_t now) {
  const uint8_t mode = IR_USE_PULLUP ? INPUT_PULLUP : INPUT;
  bool initial[NUM_SLOTS];
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    pinMode(SLOT_PINS[i], mode);
    slotDb[i].begin(digitalRead(SLOT_PINS[i]), now, SLOT_IR_DEBOUNCE_MS);
    initial[i] = beamActive(slotDb[i]);
  }
  pinMode(PIN_IR_ENTRANCE, mode);
  pinMode(PIN_IR_EXIT, mode);
  entranceDb.begin(digitalRead(PIN_IR_ENTRANCE), now, GATE_IR_DEBOUNCE_MS);
  exitDb.begin(digitalRead(PIN_IR_EXIT), now, GATE_IR_DEBOUNCE_MS);

  occupancy.begin(NUM_SLOTS, initial, now);
  logEvent("SENSOR", "Boot occupancy: %u/%u free", occupancy.freeCount(), NUM_SLOTS);
}

// ---------------------------------------------------------------------------
//  Per-loop processing
// ---------------------------------------------------------------------------
static void processSlots(uint32_t now) {
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    if (!slotDb[i].update(digitalRead(SLOT_PINS[i]), now)) continue;
    const bool occ = beamActive(slotDb[i]);
    const uint8_t ev = occupancy.onSlotChanged(i, occ, now);
    emit(occ ? EventType::SlotOccupied : EventType::SlotFreed, i + 1);
    logEvent("SLOT", "Slot %u -> %s | free %u/%u | available %u", i + 1, occ ? "OCCUPIED" : "FREE",
             occupancy.freeCount(), NUM_SLOTS, occupancy.available());
    if (ev & OEV_ENTRY_CONFIRMED) {
      bumpCounter(counters.entries);
      bumpCounter(counters.entriesToday);
      emit(EventType::EntryConfirmed, i + 1);
      logEvent("ENTRY", "Confirmed in slot %u (entries=%lu)", i + 1,
               static_cast<unsigned long>(counters.entries));
    }
  }
  if (occupancy.occupiedCount() > counters.peakOccupiedToday) {
    counters.peakOccupiedToday = occupancy.occupiedCount();
    countersDirty = true;
  }

  const uint8_t tev = occupancy.tick(now);
  if (tev & OEV_RESERVATION_EXPIRED) {
    bumpCounter(counters.abandoned);
    emit(EventType::EntryAbandoned, 0);
    logEvent("ENTRY", "Reservation expired: car admitted but no slot filled");
  }
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) {
    setFault(FAULT_SLOT_FLAP_FIRST + i, occupancy.flapping(i));
  }
}

static void processEntrance(uint32_t now) {
  entranceDb.update(digitalRead(PIN_IR_ENTRANCE), now);
  const bool allow = occupancy.available() > 0;
  const uint16_t ev = entranceGate.update(beamActive(entranceDb), allow, now);

  if (ev & GEV_ADMITTED) {
    occupancy.reserve(now);  // available() > 0 was checked, so this succeeds
    bumpCounter(counters.entranceTriggers);
    Display::banner("WELCOME");
    emit(EventType::EntryAdmitted, 0);
    logEvent("GATE", "Entrance OPENING (available now %u, in transit %u)",
             occupancy.available(), occupancy.inTransit());
  }
  if (ev & GEV_DENIED) {
    bumpCounter(counters.denied);
    bumpCounter(counters.deniedToday);
    Display::banner("PARKING FULL", "Please wait");
    emit(EventType::EntryDenied, 0);
    logEvent("GATE", "Entrance denied: no available slot");
  }
  if (ev & GEV_REVERSED) {
    emit(EventType::GateReversed, 1);
    logEvent("GATE", "Entrance beam blocked while closing - reopening");
  }
  if (ev & GEV_FULLY_OPEN)    logEvent("GATE", "Entrance OPEN");
  if (ev & GEV_CLOSING)       logEvent("GATE", "Entrance CLOSING");
  if (ev & GEV_FULLY_CLOSED)  logEvent("GATE", "Entrance CLOSED");
  if (ev & GEV_BLOCKED_FAULT) setFault(FAULT_ENTRANCE_IR_BLOCKED, true);
  if (ev & GEV_BLOCKED_CLEAR) setFault(FAULT_ENTRANCE_IR_BLOCKED, false);
  if (ev & GEV_ANGLE_CHANGED) writeServo(entranceServo, PIN_SERVO_ENTRANCE, entranceGate.angle());
  maybeDetach(entranceServo, entranceGate, now);
}

static void processExit(uint32_t now) {
  exitDb.update(digitalRead(PIN_IR_EXIT), now);
  const uint16_t ev = exitGate.update(beamActive(exitDb), true, now);

  if (ev & GEV_ADMITTED) {
    bumpCounter(counters.exitTriggers);
    Display::banner("THANK YOU");
    logEvent("GATE", "Exit OPENING");
  }
  if (ev & GEV_PASSAGE) {
    bumpCounter(counters.exits);
    bumpCounter(counters.exitsToday);
    emit(EventType::ExitPassage, 0);
    logEvent("EXIT", "Vehicle passed exit (exits=%lu)", static_cast<unsigned long>(counters.exits));
  }
  if (ev & GEV_REVERSED) {
    emit(EventType::GateReversed, 2);
    logEvent("GATE", "Exit beam blocked while closing - reopening");
  }
  if (ev & GEV_FULLY_OPEN)    logEvent("GATE", "Exit OPEN");
  if (ev & GEV_CLOSING)       logEvent("GATE", "Exit CLOSING");
  if (ev & GEV_FULLY_CLOSED)  logEvent("GATE", "Exit CLOSED");
  if (ev & GEV_BLOCKED_FAULT) setFault(FAULT_EXIT_IR_BLOCKED, true);
  if (ev & GEV_BLOCKED_CLEAR) setFault(FAULT_EXIT_IR_BLOCKED, false);
  if (ev & GEV_ANGLE_CHANGED) writeServo(exitServo, PIN_SERVO_EXIT, exitGate.angle());
  maybeDetach(exitServo, exitGate, now);
}

// Roll "today" counters at local midnight (Asia/Manila) once SNTP has synced.
static void processDay() {
  const uint32_t day = Net::localDayKey();
  if (day == 0 || day == counters.dayKey) return;
  if (counters.rollDay(day)) {
    logEvent("STATS", "New day %lu - daily counters reset", static_cast<unsigned long>(day));
  }
  countersDirty = true;
}

// Signature of everything the dashboard shows; a change triggers a push.
static uint32_t stateSignature() {
  uint32_t h = 2166136261u;
  auto mix = [&h](uint32_t v) { h ^= v; h *= 16777619u; };
  for (uint8_t i = 0; i < NUM_SLOTS; ++i) mix(occupancy.occupied(i) ? 1 : 0);
  mix(occupancy.available());
  mix(occupancy.inTransit());
  mix(entranceGate.state() == GateState::Closed ? 0 : 1);
  mix(exitGate.state() == GateState::Closed ? 0 : 1);
  mix(faults);
  mix(counters.entries);
  mix(counters.exits);
  mix(counters.denied);
  return h;
}

static void processCloud(uint32_t now) {
  const bool online = Net::connected();
  if (online && !wasOnline) {
    forcePublish = true;
    Display::banner("Wi-Fi connected", WiFi.localIP().toString().c_str());
  }
  wasOnline = online;

  PushResult r;
  while (Cloud::pollResult(r)) {
    if (r.ok) {
      if (r.pushCount <= 3 || r.pushCount % 50 == 0 || r.eventsSent) {
        logEvent("CLOUD", "Synced (HTTP %d, pushes=%lu, events=%u)", r.httpCode,
                 static_cast<unsigned long>(r.pushCount), r.eventsSent);
      }
    } else {
      logEvent("CLOUD", "Push failed (HTTP %d, %lu in a row) - check URL, API key, internet",
               r.httpCode, static_cast<unsigned long>(r.consecutiveFailures));
    }
  }

  if (!Cloud::configured()) return;
  const uint32_t sig = stateSignature();
  const bool changed = sig != lastSignature;
  const uint32_t since = now - lastPublishMs;
  if (forcePublish || since >= CLOUD_HEARTBEAT_MS || (changed && since >= CLOUD_MIN_PUSH_GAP_MS)) {
    // Gather everything that touches drivers BEFORE Cloud::publish() takes its
    // spinlock: only plain memory copies happen inside a critical section.
    TelemetrySnapshot s;
    s.total = NUM_SLOTS;
    s.freeSlots = occupancy.freeCount();
    s.available = occupancy.available();
    s.inTransit = occupancy.inTransit();
    for (uint8_t i = 0; i < NUM_SLOTS; ++i) s.slots[i] = occupancy.occupied(i);
    s.entrance = entranceGate.state();
    s.exit = exitGate.state();
    s.counters = counters;
    s.uptimeS = uptimeSeconds();
    s.rssi = Net::rssi();
    s.heapFree = ESP.getFreeHeap();
    s.heapMin = ESP.getMinFreeHeap();
    s.loopStackHwm = uxTaskGetStackHighWaterMark(nullptr);
    s.wifiReconnects = Net::reconnects();
    s.faults = faults;
    Cloud::publish(s);
    lastPublishMs = now;
    lastSignature = sig;
    forcePublish = false;
  }
}

static const char* statusLine() {
  if (portalMode) return "SETUP MODE";
  if (faults & ~faultMask(FAULT_LCD_MISSING)) return "! CHECK SENSORS";
  if (occupancy.inTransit() > 0) return "";  // Display shows "N car(s) arriving"
  if (settings.hasWifi() && !Net::connected() && millis() > 20000) return "Wi-Fi offline";
  return "";
}

// ---------------------------------------------------------------------------
//  Arduino entry points
// ---------------------------------------------------------------------------
void setup() {
  Serial.begin(SERIAL_BAUD);
  const uint32_t bootMs = millis();
  logEvent("BOOT", "=== Smart Parking Monitor v%s ===", FW_VERSION);

  configureWatchdog();
  initServos(bootMs);       // gates closed and controllable immediately
  initSensors(bootMs);

  if (!Display::begin()) setFault(FAULT_LCD_MISSING, true);
  Display::banner("Smart Parking", "FW v" FW_VERSION);

  if (!Storage::begin()) setFault(FAULT_STORAGE, true);
  Storage::loadSettings(settings);
  Storage::loadCounters(counters);

  portalMode = Portal::requested() || !settings.hasWifi();
  if (portalMode) {
    Portal::begin(settings);
    Display::banner("SETUP MODE", Portal::apName(), 5000);
  } else {
    Net::begin(settings.ssid, settings.pass, settings.deviceId, settings.otaPass);
    Cloud::begin(settings);
  }
  emit(EventType::Boot, 0);
  logEvent("BOOT", "Ready in %lu ms - gates active", static_cast<unsigned long>(millis() - bootMs));
}

void loop() {
  const uint32_t now = millis();
  esp_task_wdt_reset();

  processSlots(now);
  processEntrance(now);
  processExit(now);

  if (portalMode) {
    Portal::update(now);
  } else {
    Net::update(now);
    processDay();
    processCloud(now);
  }

  Storage::saveCountersIfDue(counters, countersDirty, now);
  Display::update(now, occupancy.available(), occupancy.inTransit(), statusLine());
}
