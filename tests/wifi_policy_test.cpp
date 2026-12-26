#include "../src/wifi_policy.h"
#include <cassert>
#include <cstdio>

int main() {
  using P = WifiPolicy;
  P p;
  uint32_t t = UINT32_MAX - 1000;
  p.transition(t, false);
  for (uint32_t d = 0; d < 3600000; d += 1000) {
    bool retry = d == 5000 || d == 15000 || (d >= 35000 && (d - 35000) % 30000 == 0);
    assert(p.tick(t + d, false, 0, true) == (retry ? P::Retry : P::Idle));
  }
  assert(p.tick(t + 3600000, false, 0, true) == P::Idle);
  t += 3601000;
  assert(p.tick(t, true, -82, true) == P::Idle);
  assert(p.tick(t + 30000, true, -82, true) == P::Idle);
  assert(p.tick(t + 60000, true, -75, true) == P::Idle);
  assert(p.tick(t + 90000, true, -80, true) == P::Idle);
  assert(p.tick(t + 120000, true, -80, false) == P::Idle);
  assert(p.tick(t + 150000, true, -80, true) == P::Scan);
  assert(p.tick(t + 151000, false, 0, true) == P::Idle);
  assert(p.tick(t + 156000, false, 0, true) == P::Retry);
  assert(p.tick(t + 180000, true, -79, true) == P::Idle);
  for (uint32_t d = 210000; d < 750000; d += 30000)
    assert(p.tick(t + d, true, -79, true) == P::Idle);
  assert(p.sampleDue(t + 750000));
  assert(p.tick(t + 750000, true, -79, true) == P::Scan);
  assert(!P::improves(-79, -78));
  assert(!P::improves(-80, -73));
  assert(!P::improves(-69, -40));
  assert(!P::improves(-80, 0));
  assert(P::improves(-80, -72));

  WifiCandidate c;
  const uint8_t here[6] = {1}, other[6] = {2}, best[6] = {3};
  const uint8_t ssid[] = "Home";
  c.consider(here, "Home", 4, here, ssid, 4, -35);
  c.consider(here, "Hope", 4, other, ssid, 4, -31);
  c.consider(here, "Hom", 3, other, ssid, 4, -30);
  assert(c.level == -128);
  c.consider(here, "Home", 4, other, ssid, 4, -76);
  c.consider(here, "Home", 4, best, ssid, 4, -65);
  c.consider(here, "Home", 4, other, ssid, 4, -78);
  assert(c.level == -65 && !memcmp(c.id, best, 6));
  puts("Wi-Fi policy tests passed");
}
