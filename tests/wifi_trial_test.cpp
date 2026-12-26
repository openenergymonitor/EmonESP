#include "../src/wifi_trial.h"
#include <cassert>
#include <cstdio>

int main() {
  using T = WifiTrial;
  T trial;
  const char ssid[] = "12345678901234567890123456789012";
  const char psk[] = "0123456789abcdef0123456789abcdef0123456789ABCDEF0123456789ABCDEF";
  assert(!trial.stage("", 0, "", 0));
  assert(!trial.stage(ssid, 33, "", 0));
  assert(!trial.stage("a\0b", 3, "", 0));
  assert(!trial.stage("Home", 4, "badpass", 7));
  assert(!trial.stage("Home", 4, "bad\0pass", 8));
  assert(!trial.stage("Home", 4, psk, 65));
  assert(!trial.stage("Home", 4, "z123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef", 64));
  assert(trial.state == T::Empty);
  assert(trial.stage(ssid, 32, psk, 64));
  assert(!strcmp(trial.ssid, ssid) && !strcmp(trial.pass, psk));
  assert(!trial.stage("Other", 5, "", 0));
  trial.connected(ssid);
  trial.acquiredIP(1);
  assert(trial.result(70000, true) == T::Wait);

  const uint32_t base = UINT32_MAX - 1000;
  trial.begin(base);
  trial.acquiredIP(base + 10);
  assert(trial.result(base + 20, true) == T::Wait);
  trial.connected("Previous");
  trial.acquiredIP(base + 30);
  assert(trial.result(base + 40, true) == T::Wait);
  trial.connected(ssid);
  assert(trial.result(base + 50, true) == T::Wait);
  trial.acquiredIP(base + 60);
  assert(trial.result(base + 70, true) == T::Commit);
  assert(trial.result(base + 70, false) == T::Wait);
  trial.connected(nullptr);
  assert(trial.result(base + 80, true) == T::Wait);
  assert(trial.result(base + 59999, false) == T::Wait);
  assert(trial.result(base + 60000, false) == T::Rollback);

  trial = T();
  assert(trial.stage("Cafe", 4, "", 0));
  assert(!trial.pass[0] && !strcmp(trial.ssid, "Cafe"));
  trial.begin(base);
  trial.connected("Cafe");
  trial.acquiredIP(base + 60000);
  assert(trial.result(base + 60000, true) == T::Rollback);

  trial = T();
  assert(trial.stage("Home", 4, "password", 8));
  trial.begin(base);
  trial.connected("Home");
  trial.acquiredIP(base + 59999);
  assert(trial.result(base + 60500, true) == T::Commit);
  puts("Wi-Fi credential trial tests passed");
}
