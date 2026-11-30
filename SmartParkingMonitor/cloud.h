// ============================================================================
//  cloud.h — telemetry uploader running as a FreeRTOS task on Core 0.
//  Core 1 (gates/sensors/LCD) only copies plain data into a snapshot and an
//  event ring buffer under a spinlock; all networking happens on Core 0.
//  * Verified TLS (root CA bundle), one kept-alive HTTPS connection.
//  * Push on change (coalesced) + 60 s heartbeat; retries with backoff.
//  * Events queued while offline are delivered after reconnect.
// ============================================================================
#pragma once
#include <stdint.h>
#include "config.h"
#include "gate_logic.h"
#include "occupancy.h"
#include "storage.h"

// Fault bits (also used for fault_raised/fault_cleared events).
enum FaultBit : uint8_t {
  FAULT_ENTRANCE_IR_BLOCKED = 0,
  FAULT_EXIT_IR_BLOCKED     = 1,
  FAULT_LCD_MISSING         = 2,
  FAULT_STORAGE             = 3,
  FAULT_SLOT_FLAP_FIRST     = 8,   // + slot index (0-based)
};
inline uint32_t faultMask(uint8_t bit) { return 1UL << bit; }

enum class EventType : uint8_t {
  Boot = 0, EntryAdmitted, EntryConfirmed, EntryAbandoned, EntryDenied,
  ExitPassage, SlotOccupied, SlotFreed, GateReversed, FaultRaised, FaultCleared,
};

struct TelemetrySnapshot {
  uint32_t  seq = 0;
  uint8_t   total = NUM_SLOTS;
  uint8_t   freeSlots = NUM_SLOTS;
  uint8_t   available = NUM_SLOTS;
  uint8_t   inTransit = 0;
  bool      slots[MAX_SLOTS] = {};
  GateState entrance = GateState::Closed;
  GateState exit = GateState::Closed;
  Counters  counters;
  uint64_t  uptimeS = 0;
  int32_t   rssi = 0;
  uint32_t  heapFree = 0;
  uint32_t  heapMin = 0;
  uint32_t  loopStackHwm = 0;
  uint32_t  wifiReconnects = 0;
  uint32_t  faults = 0;
};

struct PushResult {
  bool     ok;
  int16_t  httpCode;
  uint32_t pushCount;
  uint32_t consecutiveFailures;
  uint8_t  eventsSent;
};

namespace Cloud {
void begin(const DeviceSettings& settings);
bool configured();
const char* bootId();

// Core 1 API (cheap, non-blocking).
void publish(TelemetrySnapshot& snap);                 // assigns seq, wakes the task
void pushEvent(EventType type, uint8_t detail, uint64_t uptimeS, uint32_t epoch);
bool pollResult(PushResult& out);                      // drain results for logging
uint32_t taskStackHwm();
uint32_t droppedEvents();
}  // namespace Cloud
