// ============================================================================
//  occupancy.h — hardware-free slot accounting (unit-tested on a PC).
//
//  * Slot sensors are the single source of truth for occupancy.
//  * "In-transit" reservations stop over-admission: a car admitted at the
//    entrance holds a reservation until a slot fills or the timeout passes.
//    available = free - inTransit, and the entrance only opens when > 0.
//  * Counters are plain data so they can be saved to NVS as one blob.
// ============================================================================
#pragma once
#include <stdint.h>
#include "config.h"

struct Counters {
  uint32_t magic            = 0x50415243;  // "PARC" — detects an empty/old NVS blob
  uint16_t version          = 1;
  uint16_t reserved         = 0;
  uint32_t entries          = 0;  // confirmed: admitted AND a slot filled
  uint32_t exits            = 0;  // exit-gate passages
  uint32_t denied           = 0;  // entrance refused while full
  uint32_t abandoned        = 0;  // admitted but no slot filled before timeout
  uint32_t entranceTriggers = 0;  // entrance openings (attempts)
  uint32_t exitTriggers     = 0;  // exit openings
  uint32_t dayKey           = 0;  // local date YYYYMMDD of the "today" counters, 0 = unknown
  uint32_t entriesToday     = 0;
  uint32_t exitsToday       = 0;
  uint32_t deniedToday      = 0;
  uint32_t peakOccupiedToday = 0;

  bool valid() const { return magic == 0x50415243 && version == 1; }
  // Roll "today" counters when the local date changes. Returns true if reset.
  bool rollDay(uint32_t newDayKey);
};

enum OccupancyEventBits : uint8_t {
  OEV_NONE                = 0,
  OEV_ENTRY_CONFIRMED     = 1 << 0,
  OEV_RESERVATION_EXPIRED = 1 << 1,
  OEV_FLAP_RAISED         = 1 << 2,
  OEV_FLAP_CLEARED        = 1 << 3,
};

class Occupancy {
 public:
  void begin(uint8_t numSlots, const bool* initialOccupied, uint32_t now,
             uint32_t reservationTimeoutMs = RESERVATION_TIMEOUT_MS,
             uint32_t flapWindowMs = SLOT_FLAP_WINDOW_MS,
             uint8_t flapThreshold = SLOT_FLAP_THRESHOLD);

  // A slot's debounced state changed. Returns OccupancyEventBits.
  uint8_t onSlotChanged(uint8_t idx, bool occupied, uint32_t now);

  // Entrance gate admitted a car. Returns false (and reserves nothing) if no space.
  bool reserve(uint32_t now);

  // Expire reservations and roll flap windows. Returns OccupancyEventBits.
  uint8_t tick(uint32_t now);

  uint8_t numSlots() const { return numSlots_; }
  bool    occupied(uint8_t i) const { return i < numSlots_ && occupied_[i]; }
  bool    flapping(uint8_t i) const { return i < numSlots_ && flapping_[i]; }
  uint8_t occupiedCount() const { return occupiedCount_; }
  uint8_t freeCount() const { return numSlots_ - occupiedCount_; }
  uint8_t inTransit() const { return reservations_; }
  uint8_t available() const {
    const uint8_t f = freeCount();
    return f > reservations_ ? (uint8_t)(f - reservations_) : 0;
  }
  bool    anyFlapping() const;

 private:
  void releaseOldest();

  uint8_t  numSlots_ = 0;
  bool     occupied_[MAX_SLOTS] = {};
  uint8_t  occupiedCount_ = 0;

  uint32_t reservationTimeoutMs_ = RESERVATION_TIMEOUT_MS;
  uint32_t deadlines_[MAX_SLOTS] = {};   // FIFO, oldest first
  uint8_t  reservations_ = 0;

  uint32_t flapWindowMs_ = SLOT_FLAP_WINDOW_MS;
  uint8_t  flapThreshold_ = SLOT_FLAP_THRESHOLD;
  uint32_t flapWindowStart_[MAX_SLOTS] = {};
  uint8_t  flapCount_[MAX_SLOTS] = {};
  bool     flapping_[MAX_SLOTS] = {};
};
