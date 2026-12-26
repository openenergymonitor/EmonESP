#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Keep the trial in RAM. Losing power before confirmation leaves EEPROM intact.
struct WifiTrial {
  enum Result { Wait, Commit, Rollback };
  enum State { Empty, Staged, Trying } state = Empty;
  char ssid[33] = {};
  char pass[65] = {};
  uint32_t started = 0;
  bool associated = false;
  bool gotIP = false;

  bool stage(const char *name, size_t n, const char *key, size_t k) {
    if (state != Empty || !name || !n || n > 32 || memchr(name, 0, n)) return false;
    if (k && (!key || k < 8 || k > 64 || memchr(key, 0, k))) return false;
    if (k == 64) {
      for (size_t i = 0; i < k; ++i)
        if (!strchr("0123456789abcdefABCDEF", key[i])) return false;
    }
    memcpy(ssid, name, n);
    if (k) memcpy(pass, key, k);
    state = Staged;
    return true;
  }

  void begin(uint32_t now) {
    if (state != Staged) return;
    started = now;
    state = Trying;
  }

  void connected(const char *name) {
    // The SDK's 32-byte event field need not include a trailing NUL.
    associated = state == Trying && name && !strncmp(ssid, name, 32);
    gotIP = false;
  }

  void acquiredIP(uint32_t now) {
    gotIP = associated && now - started < 60000UL;
  }

  Result result(uint32_t now, bool online) const {
    if (state != Trying) return Wait;
    if (online && gotIP) return Commit;
    return now - started >= 60000UL ? Rollback : Wait;
  }
};
