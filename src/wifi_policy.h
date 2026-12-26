#pragma once
#include <stdint.h>

// All time intervals use unsigned elapsed time, including across millis() wrap.
struct WifiPolicy {
  enum Action { Idle, Retry, Scan };
  uint32_t lastTry = 0, lastScan = 0;
  uint8_t attempts = 0;
  bool online = false, weak = false, cooling = false;

  void transition(uint32_t now, bool connected) {
    online = connected;
    weak = false;
    lastTry = now;
    attempts = 0;
  }

  bool sampleDue(uint32_t now) const {
    return online && now - lastTry >= 30000UL;
  }

  Action tick(uint32_t now, bool connected, int rssi, bool canScan) {
    if (connected != online) transition(now, connected);
    if (cooling && now - lastScan >= 600000UL) cooling = false;
    if (!connected) {
      const uint32_t wait = attempts >= 3 ? 30000UL : (5000UL << attempts);
      if (now - lastTry < wait) return Idle;
      lastTry = now;
      if (attempts < 3) ++attempts;
      return Retry;
    }
    if (!sampleDue(now)) return Idle;
    lastTry = now;
    bool previous = weak;
    weak = rssi < -75;
    if (!weak || !previous || cooling || !canScan) return Idle;
    lastScan = now;
    cooling = true;
    return Scan;
  }

  static bool improves(int current, int candidate) {
    return current < -75 && candidate < 0 && candidate >= current + 8;
  }
};

#include <string.h>

struct WifiCandidate {
  int8_t level = -128;
  uint8_t id[6] = {};

  void consider(const uint8_t *current, const char *wanted, size_t length,
                const uint8_t *bssid, const uint8_t *ssid, size_t size, int8_t signal) {
    if (signal >= 0 || signal <= level || length != size || size > 32 ||
        memcmp(wanted, ssid, size) || !memcmp(current, bssid, 6)) return;
    memcpy(id, bssid, 6);
    level = signal;
  }
};
