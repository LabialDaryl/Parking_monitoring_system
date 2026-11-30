// ============================================================================
//  gate_logic.h — hardware-free boom-gate state machine (unit-tested on a PC).
//
//  CLOSED --beam && mayOpen--> OPENING --at open angle--> OPEN
//  OPEN --beam clears--> WAITING_TO_CLOSE --delay--> CLOSING --at closed--> CLOSED
//  WAITING_TO_CLOSE --beam--> OPEN          CLOSING --beam--> OPENING (anti-crush)
//
//  Safety invariant: the gate never moves toward closed while the beam is blocked.
// ============================================================================
#pragma once
#include <stdint.h>

enum class GateState : uint8_t { Closed = 0, Opening, Open, WaitingToClose, Closing };

const char* gateStateName(GateState s);

// Event bit flags returned by GateLogic::update().
enum GateEventBits : uint16_t {
  GEV_NONE          = 0,
  GEV_ADMITTED      = 1 << 0,  // started opening for a vehicle (counts a trigger/admission)
  GEV_DENIED        = 1 << 1,  // beam became active while closed and not allowed to open
  GEV_FULLY_OPEN    = 1 << 2,
  GEV_CLOSE_PENDING = 1 << 3,  // beam cleared, close countdown started
  GEV_HOLD          = 1 << 4,  // beam re-blocked during countdown
  GEV_CLOSING       = 1 << 5,
  GEV_REVERSED      = 1 << 6,  // anti-crush: re-opened while closing
  GEV_FULLY_CLOSED  = 1 << 7,
  GEV_PASSAGE       = 1 << 8,  // beam blocked >= minPassageMs and cleared after gate fully opened
  GEV_BLOCKED_FAULT = 1 << 9,  // beam blocked continuously for blockedFaultMs
  GEV_BLOCKED_CLEAR = 1 << 10, // that fault cleared
  GEV_ANGLE_CHANGED = 1 << 11, // servo must be written with angle()
};

struct GateConfig {
  int      closedAngle     = 0;
  int      openAngle       = 90;
  int      stepDeg         = 2;
  uint32_t stepIntervalMs  = 15;
  uint32_t closeDelayMs    = 2000;
  uint32_t minPassageMs    = 400;
  uint32_t blockedFaultMs  = 180000;
};

class GateLogic {
 public:
  void begin(const GateConfig& cfg, uint32_t now);

  // beamActive: debounced "vehicle present" at this gate.
  // mayOpen:    permission to open (entrance: available slots > 0; exit: always true).
  // Returns a bitmask of GateEventBits.
  uint16_t update(bool beamActive, bool mayOpen, uint32_t now);

  GateState state() const { return state_; }
  int angle() const { return angle_; }
  bool blockedFault() const { return blockedFault_; }
  bool isIdle() const { return state_ == GateState::Closed || state_ == GateState::Open; }
  uint32_t lastMoveMs() const { return lastMoveMs_; }

 private:
  int stepToward(int target) const;

  GateConfig cfg_{};
  GateState  state_ = GateState::Closed;
  int        angle_ = 0;
  uint32_t   lastStepMs_ = 0;
  uint32_t   lastMoveMs_ = 0;
  uint32_t   clearSinceMs_ = 0;
  bool       prevBeam_ = false;
  uint32_t   blockStartMs_ = 0;
  bool       reachedOpenThisBlock_ = false;
  bool       blockedFault_ = false;
};
