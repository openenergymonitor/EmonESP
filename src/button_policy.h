#pragma once
#include <stdint.h>

// Sample only while the pin is an input. Commit short presses on release so
// entering setup or factory reset cannot first toggle the controlled output.
struct ButtonPolicy {
  enum Action { None, Toggle, Setup, Reset };
  uint32_t since = 0, edge = 0;
  bool raw = false, stable = false, blocked = false;

  Action sample(uint32_t now, bool pressed, bool updating,
                uint32_t setupMs, uint32_t resetMs) {
    if (pressed != raw) {
      edge = now;
      raw = pressed;
    }
    if (updating && (pressed || stable)) blocked = true;
    if (raw != stable && now - edge >= 30) {
      stable = raw;
      if (stable) {
        since = edge;
      } else {
        const uint32_t duration = edge - since;
        if (blocked) {
          blocked = false;
          return None;
        }
        // A blocking network call may have hidden the actual release.
        // Never infer a destructive action or open setup from a missed hold.
        if (duration >= resetMs) return None;
        if (duration >= setupMs) return Setup;
        if (duration >= 100) return Toggle;
      }
    }
    if (!raw && !stable) blocked = false;
    if (stable && raw && !blocked && now - since >= resetMs) {
      blocked = true;
      return Reset;
    }
    return None;
  }
};
