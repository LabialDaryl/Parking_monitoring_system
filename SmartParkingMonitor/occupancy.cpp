#include "occupancy.h"

bool Counters::rollDay(uint32_t newDayKey) {
  if (newDayKey == 0 || newDayKey == dayKey) return false;
  const bool hadDay = dayKey != 0;
  dayKey = newDayKey;
  if (!hadDay) return false;  // first time we learn the date: keep counts
  entriesToday = exitsToday = deniedToday = peakOccupiedToday = 0;
  return true;
}

void Occupancy::begin(uint8_t numSlots, const bool* initialOccupied, uint32_t now,
                      uint32_t reservationTimeoutMs, uint32_t flapWindowMs,
                      uint8_t flapThreshold) {
  numSlots_ = numSlots > MAX_SLOTS ? MAX_SLOTS : numSlots;
  reservationTimeoutMs_ = reservationTimeoutMs;
  flapWindowMs_ = flapWindowMs;
  flapThreshold_ = flapThreshold;
  reservations_ = 0;
  occupiedCount_ = 0;
  for (uint8_t i = 0; i < numSlots_; ++i) {
    occupied_[i] = initialOccupied ? initialOccupied[i] : false;
    if (occupied_[i]) occupiedCount_++;
    flapWindowStart_[i] = now;
    flapCount_[i] = 0;
    flapping_[i] = false;
  }
}

void Occupancy::releaseOldest() {
  if (reservations_ == 0) return;
  for (uint8_t i = 1; i < reservations_; ++i) deadlines_[i - 1] = deadlines_[i];
  reservations_--;
}

bool Occupancy::reserve(uint32_t now) {
  if (available() == 0 || reservations_ >= MAX_SLOTS) return false;
  deadlines_[reservations_++] = now + reservationTimeoutMs_;
  return true;
}

uint8_t Occupancy::onSlotChanged(uint8_t idx, bool occ, uint32_t now) {
  if (idx >= numSlots_ || occupied_[idx] == occ) return OEV_NONE;
  uint8_t ev = OEV_NONE;

  occupied_[idx] = occ;
  if (occ) {
    occupiedCount_++;
    if (reservations_ > 0) {
      releaseOldest();
      ev |= OEV_ENTRY_CONFIRMED;
    }
  } else {
    occupiedCount_--;
  }
  // A car parking while reservations exceed what is free cannot happen, but
  // keep the invariant reservations <= free so available() stays meaningful.
  while (reservations_ > freeCount()) releaseOldest();

  // Flap detection: too many changes inside one window.
  if (flapCount_[idx] < 255) flapCount_[idx]++;
  if (!flapping_[idx] && flapCount_[idx] > flapThreshold_) {
    flapping_[idx] = true;
    ev |= OEV_FLAP_RAISED;
  }
  (void)now;
  return ev;
}

uint8_t Occupancy::tick(uint32_t now) {
  uint8_t ev = OEV_NONE;
  // Deadlines are FIFO; compare with signed difference so millis() wrap is safe.
  while (reservations_ > 0 && (int32_t)(now - deadlines_[0]) >= 0) {
    releaseOldest();
    ev |= OEV_RESERVATION_EXPIRED;
  }
  for (uint8_t i = 0; i < numSlots_; ++i) {
    if ((uint32_t)(now - flapWindowStart_[i]) >= flapWindowMs_) {
      const bool nowFlapping = flapCount_[i] > flapThreshold_;
      if (flapping_[i] && !nowFlapping) ev |= OEV_FLAP_CLEARED;
      if (!flapping_[i] && nowFlapping) ev |= OEV_FLAP_RAISED;
      flapping_[i] = nowFlapping;
      flapCount_[i] = 0;
      flapWindowStart_[i] = now;
    }
  }
  return ev;
}

bool Occupancy::anyFlapping() const {
  for (uint8_t i = 0; i < numSlots_; ++i) if (flapping_[i]) return true;
  return false;
}
