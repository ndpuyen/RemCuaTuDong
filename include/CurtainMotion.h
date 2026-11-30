#pragma once

#include <stdint.h>
#include "CurtainPosition.h"

// Hardware-independent motion/lock state. All times use wrap-safe millis math.
class CurtainMotion {
 public:
  static constexpr uint32_t STEP_MS = 40;       // 100 steps = 4 seconds
  static constexpr uint32_t ENDPOINT_TIMEOUT_MS = 8000;
  enum Fault { NONE, ENDPOINT_TIMEOUT, LIMIT_CONFLICT, INTERRUPTED, STORAGE };

  // Demo only: emulate endpoint arrival from the servo's timed position model.
  // Hardware mode remains the default and still requires physical switches.
  explicit CurtainMotion(bool automaticLimits = false) : automaticLimits_(automaticLimits) {}

  void begin(int position, Fault fault = NONE) {
    position_ = target_ = startPosition_ = curtainPercentValid(position) ? position : 100;
    moving_ = false;
    fault_ = fault;
    awaitingCommand_ = fault != NONE;
    ++revision_;
  }

  // Call tick before checking a new request: repeated requests cannot postpone
  // an expired deadline. Same-target retries never restart the movement timer.
  bool request(int target, uint32_t now, bool openLimit, bool closedLimit) {
    tick(now, openLimit, closedLimit);
    if (!curtainPercentValid(target) || jammed()) return false;
    const bool wasAwaiting = awaitingCommand_;
    awaitingCommand_ = false;
    if (moving_ && target == target_) return true;
    if (!moving_ && target == position_ && target != 0 && target != 100) {
      if (wasAwaiting) ++revision_;
      return true;
    }
    if (!moving_ && target == position_ &&
        ((target == 100 && openLimit) || (target == 0 && closedLimit))) {
      if (wasAwaiting) ++revision_;
      return true;
    }
    startPosition_ = position_;
    target_ = target;
    started_ = now;
    moving_ = true;
    ++revision_;
    // A switch already at the requested endpoint confirms without driving.
    tick(now, openLimit, closedLimit);
    return !jammed();
  }

  void tick(uint32_t now, bool openLimit, bool closedLimit) {
    if (openLimit && closedLimit) {
      latchFault(LIMIT_CONFLICT);
      return;
    }
    if (jammed() || !moving_) return;
    const int direction = target_ > startPosition_ ? 1 :
                          (target_ < startPosition_ ? -1 : (target_ == 100 ? 1 : -1));
    // Only the switch in the travel direction stops this movement. The source
    // switch may still be pressed while departing an endpoint.
    if ((direction > 0 && openLimit) || (direction < 0 && closedLimit)) {
      finish(direction > 0 ? 100 : 0);
      return;
    }
    const uint32_t elapsed = static_cast<uint32_t>(now - started_);
    if ((target_ == 0 || target_ == 100) && elapsed >= ENDPOINT_TIMEOUT_MS) {
      latchFault(ENDPOINT_TIMEOUT);
      return;
    }
    const int distance = target_ > startPosition_ ? target_ - startPosition_ : startPosition_ - target_;
    const uint32_t steps = elapsed / STEP_MS;
    const int travelled = steps < static_cast<uint32_t>(distance) ? static_cast<int>(steps) : distance;
    position_ = startPosition_ + direction * travelled;
    // In a Wokwi demo, endpoints also finish by the servo model. This does not
    // measure a physical switch or detect a mechanically blocked real motor.
    if (travelled == distance && (automaticLimits_ || (target_ != 0 && target_ != 100))) finish(target_);
  }

  bool reset(bool openLimit, bool closedLimit) {
    // Stop/cancel even if clearing is rejected. Both switches active is unsafe.
    moving_ = false;
    target_ = position_;
    awaitingCommand_ = true;
    if (openLimit && closedLimit) {
      latchFault(LIMIT_CONFLICT);
      return false;
    }
    fault_ = NONE;
    ++revision_;
    return true;
  }

  void latchFault(Fault fault) {
    if (jammed()) return; // preserve the first cause and avoid repeated events
    fault_ = fault;
    moving_ = false;
    target_ = position_; // cancel, never queue a previous target
    awaitingCommand_ = true;
    ++revision_;
  }

  int position() const { return position_; } // model estimate; endpoints confirmed by switches
  int target() const { return target_; }
  bool moving() const { return moving_; }
  bool jammed() const { return fault_ != NONE; }
  bool awaitingCommand() const { return awaitingCommand_; }
  Fault fault() const { return fault_; }
  uint32_t revision() const { return revision_; }
  const char* faultName() const {
    switch (fault_) {
      case ENDPOINT_TIMEOUT: return "ENDPOINT_TIMEOUT";
      case LIMIT_CONFLICT: return "LIMIT_CONFLICT";
      case INTERRUPTED: return "INTERRUPTED";
      case STORAGE: return "STORAGE";
      default: return "NONE";
    }
  }
  const char* status() const {
    if (jammed()) return "JAMMED";
    if (awaitingCommand_) return "STOPPED";
    if (moving_) return target_ > startPosition_ || target_ == 100 ? "MOVING_OPEN" : "MOVING_CLOSE";
    return curtainStatus(position_);
  }

 private:
  void finish(int position) {
    position_ = target_ = position;
    moving_ = false;
    ++revision_;
  }
  int position_ = 100, target_ = 100, startPosition_ = 100;
  bool moving_ = false, awaitingCommand_ = false;
  const bool automaticLimits_;
  Fault fault_ = NONE;
  uint32_t started_ = 0, revision_ = 0;
};

class DebouncedInput {
 public:
  static constexpr uint32_t DEBOUNCE_MS = 30;
  void begin(bool active, uint32_t now) { stable_ = raw_ = active; changed_ = now; }
  bool update(bool active, uint32_t now) {
    if (active != raw_) { raw_ = active; changed_ = now; }
    if (raw_ == stable_ || static_cast<uint32_t>(now - changed_) < DEBOUNCE_MS) return false;
    stable_ = raw_;
    return true;
  }
  bool active() const { return stable_; }
 private:
  bool stable_ = false, raw_ = false;
  uint32_t changed_ = 0;
};
