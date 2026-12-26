#pragma once
#include <stdint.h>

// Keep indices only. The ESP8266 scan API owns the underlying records.
struct ScanList {
  enum { Capacity = 12 };
  uint8_t count = 0;
  uint8_t index[Capacity];
  int8_t level[Capacity];

  void insert(uint8_t id, int8_t rssi) {
    unsigned pos = count;
    while (pos && level[pos - 1] < rssi) {
      if (pos < Capacity) {
        level[pos] = level[pos - 1];
        index[pos] = index[pos - 1];
      }
      --pos;
    }
    if (pos == Capacity) return;
    index[pos] = id;
    level[pos] = rssi;
    if (count < Capacity) ++count;
  }
};
