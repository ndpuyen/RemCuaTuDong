#pragma once

#include <stdint.h>

// Returns -1 while holding, 0 for CLOSE, 1 for OPEN.
// A candidate must stay beyond the same threshold for the full hold time.
class LightHold {
 public:
  LightHold(int closeThreshold, int openThreshold, uint32_t holdMs)
      : closeThreshold_(closeThreshold), openThreshold_(openThreshold), holdMs_(holdMs) {}

  int update(int adc, bool currentlyOpen, uint32_t now) {
    return updatePosition(adc, currentlyOpen ? 100 : 0, now);
  }

  int updatePosition(int adc, int currentPercent, uint32_t now) {
    const int wanted = adc <= closeThreshold_ ? 0 : (adc >= openThreshold_ ? 1 : -1);
    if (wanted < 0 || (wanted == 0 && currentPercent == 0) ||
        (wanted == 1 && currentPercent == 100)) {
      cancel();
      return -1;
    }
    if (candidate_ != wanted) {
      candidate_ = wanted;
      since_ = now;
      return -1;
    }
    if (static_cast<uint32_t>(now - since_) < holdMs_) return -1;
    cancel();
    return wanted;
  }

  void cancel() { candidate_ = -1; }
  int candidate() const { return candidate_; }

 private:
  int closeThreshold_;
  int openThreshold_;
  uint32_t holdMs_;
  int candidate_ = -1;
  uint32_t since_ = 0;
};
