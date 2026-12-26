#include "../src/button_policy.h"
#include "../src/scan_list.h"
#include "../src/mqtt_payload.h"
#include <cassert>
#include <cstdio>

int main() {
  using B = ButtonPolicy;
  B button;
  uint32_t base = UINT32_MAX - 100;
  const auto press = [&](uint32_t t, bool down, bool ota = false) {
    return button.sample(base + t, down, ota, 5000, 10000);
  };
  assert(press(0, true) == B::None);
  assert(press(5, false) == B::None);
  assert(press(20, true) == B::None);
  assert(press(50, true) == B::None);
  assert(press(200, false) == B::None);
  assert(press(230, false) == B::Toggle);
  assert(press(240, false) == B::None);
  assert(press(300, true) == B::None);
  assert(press(400, true) == B::None);
  assert(press(5300, false) == B::None);
  assert(press(5330, false) == B::Setup);
  assert(press(6000, true) == B::None);
  assert(press(6100, true) == B::None);
  assert(press(16000, true) == B::Reset);
  assert(press(16010, true) == B::None);
  assert(press(16100, false) == B::None);
  assert(press(16135, false) == B::None);
  assert(press(17000, true, true) == B::None);
  assert(press(17100, true, true) == B::None);
  assert(press(28000, true) == B::None);
  assert(press(28100, false) == B::None);
  assert(press(28140, false) == B::None);

  // If a stalled loop missed the exact reset threshold, do not infer a
  // factory reset or setup request from a release first observed too late.
  assert(press(30000, true) == B::None);
  assert(press(30100, true) == B::None);
  assert(press(39900, true) == B::None);
  assert(press(40100, false) == B::None);
  assert(press(40200, false) == B::None);

  ScanList list;
  for (int i = 0; i < 80; ++i) list.insert(i, i - 100);
  list.insert(80, -110);
  assert(list.count == ScanList::Capacity);
  for (int i = 0; i < list.count; ++i) {
    assert(list.index[i] == 79 - i);
    assert(list.level[i] == -21 - i);
  }

  assert(connectFits(128, 7, 40, 60, false));
  assert(!connectFits(128, 7, 40, 61, false));
  assert(!connectFits(128, 7, 40, 60, true));
  assert(!connectFits(128, SIZE_MAX, 0, 0, false));
  assert(!connectFits(128, 7, SIZE_MAX, 0, false));
  assert(!connectFits(20, 0, 0, 0, false));
  assert(subscribeFits(128, 118));
  assert(!subscribeFits(128, 119));
  assert(!subscribeFits(128, SIZE_MAX));
  assert(!subscribeFits(9, 1));
  puts("Button, scan and MQTT bounds tests passed");
}
