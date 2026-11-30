#include "gate_logic.h"

const char* gateStateName(GateState s) {
  switch (s) {
    case GateState::Closed:         return "closed";
    case GateState::Opening:        return "opening";
    case GateState::Open:           return "open";
    case GateState::WaitingToClose: return "waiting_to_close";
    case GateState::Closing:        return "closing";
  }
  return "unknown";
}

void GateLogic::begin(const GateConfig& cfg, uint32_t now) {
  cfg_ = cfg;
  state_ = GateState::Closed;
  angle_ = cfg_.closedAngle;
  lastStepMs_ = now;
  lastMoveMs_ = now;
  clearSinceMs_ = now;
  prevBeam_ = false;
  blockStartMs_ = now;
  reachedOpenThisBlock_ = false;
  blockedFault_ = false;
}

int GateLogic::stepToward(int target) const {
  if (angle_ < target) {
    const int next = angle_ + cfg_.stepDeg;
    return next > target ? target : next;
  }
  if (angle_ > target) {
    const int next = angle_ - cfg_.stepDeg;
    return next < target ? target : next;
  }
  return angle_;
}

uint16_t GateLogic::update(bool beam, bool mayOpen, uint32_t now) {
  uint16_t ev = GEV_NONE;

  // ---- Beam edge tracking: passage counting and blocked-fault detection ----
  const bool rising  = beam && !prevBeam_;
  const bool falling = !beam && prevBeam_;
  if (rising) {
    blockStartMs_ = now;
    reachedOpenThisBlock_ = (state_ == GateState::Open || state_ == GateState::WaitingToClose);
  }
  if (beam && state_ == GateState::Open) {
    reachedOpenThisBlock_ = true;
  }
  if (falling) {
    if (reachedOpenThisBlock_ && (uint32_t)(now - blockStartMs_) >= cfg_.minPassageMs) {
      ev |= GEV_PASSAGE;
    }
    reachedOpenThisBlock_ = false;
    if (blockedFault_) {
      blockedFault_ = false;
      ev |= GEV_BLOCKED_CLEAR;
    }
  }
  if (beam && !blockedFault_ && (uint32_t)(now - blockStartMs_) >= cfg_.blockedFaultMs) {
    blockedFault_ = true;
    ev |= GEV_BLOCKED_FAULT;
  }
  prevBeam_ = beam;

  // ---- State machine ----
  switch (state_) {
    case GateState::Closed:
      if (beam) {
        if (mayOpen) {
          state_ = GateState::Opening;
          lastStepMs_ = now - cfg_.stepIntervalMs;  // first step immediately
          ev |= GEV_ADMITTED;
        } else if (rising) {
          ev |= GEV_DENIED;
        }
      }
      break;

    case GateState::Opening:
      if ((uint32_t)(now - lastStepMs_) >= cfg_.stepIntervalMs) {
        lastStepMs_ = now;
        angle_ = stepToward(cfg_.openAngle);
        lastMoveMs_ = now;
        ev |= GEV_ANGLE_CHANGED;
        if (angle_ == cfg_.openAngle) {
          state_ = GateState::Open;
          if (beam) reachedOpenThisBlock_ = true;
          ev |= GEV_FULLY_OPEN;
        }
      }
      break;

    case GateState::Open:
      if (!beam) {
        state_ = GateState::WaitingToClose;
        clearSinceMs_ = now;
        ev |= GEV_CLOSE_PENDING;
      }
      break;

    case GateState::WaitingToClose:
      if (beam) {
        state_ = GateState::Open;
        reachedOpenThisBlock_ = true;
        ev |= GEV_HOLD;
      } else if ((uint32_t)(now - clearSinceMs_) >= cfg_.closeDelayMs) {
        state_ = GateState::Closing;
        lastStepMs_ = now - cfg_.stepIntervalMs;
        ev |= GEV_CLOSING;
      }
      break;

    case GateState::Closing:
      if (beam) {
        // Anti-crush: reverse immediately, no new admission counted.
        state_ = GateState::Opening;
        lastStepMs_ = now - cfg_.stepIntervalMs;
        ev |= GEV_REVERSED;
      } else if ((uint32_t)(now - lastStepMs_) >= cfg_.stepIntervalMs) {
        lastStepMs_ = now;
        angle_ = stepToward(cfg_.closedAngle);
        lastMoveMs_ = now;
        ev |= GEV_ANGLE_CHANGED;
        if (angle_ == cfg_.closedAngle) {
          state_ = GateState::Closed;
          ev |= GEV_FULLY_CLOSED;
        }
      }
      break;
  }
  return ev;
}
