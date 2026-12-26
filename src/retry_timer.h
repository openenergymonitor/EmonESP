#pragma once
#include <stdint.h>

// Record attempts, including failed ones. Subtraction is safe across millis() wrap.
struct RetryTimer {
  uint32_t last = 0;
  bool armed = false;

  bool take(uint32_t now, uint32_t interval) {
    if (armed && now - last < interval) return false;
    last = now;
    armed = true;
    return true;
  }
};

// Short deferred web actions reserve zero for "not scheduled".
inline uint32_t scheduleAfter(uint32_t now, uint32_t delayMs) {
  const uint32_t deadline = now + delayMs;
  return deadline ? deadline : 1;
}

inline bool timerDue(uint32_t now, uint32_t deadline) {
  return deadline && uint32_t(now - deadline) < 0x80000000UL;
}
