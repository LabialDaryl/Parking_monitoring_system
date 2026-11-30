// ============================================================================
//  debounce.h — hardware-free software debouncer (unit-tested on a PC).
//  Feed it raw readings with a timestamp; it reports the stable level.
// ============================================================================
#pragma once
#include <stdint.h>

struct Debouncer {
  uint32_t debounceMs      = 50;
  int      raw             = 1;
  int      stable          = 1;
  uint32_t lastRawChangeMs = 0;
  bool     changed         = false;   // stable level changed on the last update()

  void begin(int initialLevel, uint32_t now, uint32_t debounce) {
    debounceMs = debounce;
    raw = stable = initialLevel;
    lastRawChangeMs = now;
    changed = false;
  }

  // Returns true when the stable level changed during this call.
  bool update(int reading, uint32_t now) {
    changed = false;
    if (reading != raw) {
      raw = reading;
      lastRawChangeMs = now;
    }
    // Unsigned subtraction is wrap-safe across the 49.7-day millis() rollover.
    if (stable != raw && (uint32_t)(now - lastRawChangeMs) >= debounceMs) {
      stable = raw;
      changed = true;
    }
    return changed;
  }

  bool isLevel(int level) const { return stable == level; }
};
