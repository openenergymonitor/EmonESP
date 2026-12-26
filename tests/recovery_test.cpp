#include "../src/retry_timer.h"
#include "../src/mqtt_payload.h"
#include "../src/upload_session.h"
#include <cassert>
#include <cstdio>

int main() {
  const uint32_t boundaries[] = {0, 0x80000000U, 0xffffffffU};
  for (uint32_t t : boundaries) {
    RetryTimer retry;
    assert(retry.take(t - 100, 5000));
    assert(!retry.take(t, 5000));
    assert(!retry.take(t + 4899, 5000));
    assert(retry.take(t + 4900, 5000));
    retry.armed = false;
    assert(retry.take(t + 4901, 5000));
    const auto deadline = scheduleAfter(t - 500, 1000);
    assert(!timerDue(t, deadline));
    assert(timerDue(t + 500, deadline));
    assert(!timerDue(t, 0));
  }
  assert(!timerDue(UINT32_MAX, scheduleAfter(UINT32_MAX - 999, 1000)));
  assert(timerDue(1, scheduleAfter(UINT32_MAX - 999, 1000)));

  char value[4];
  const unsigned char valid[] = {'O','f','f'};
  const unsigned char invalid[] = {'O',0,'n'};
  assert(copyCommand(value, valid, sizeof(valid)) && !strcmp(value, "Off"));
  assert(!copyCommand(value, invalid, sizeof(invalid)));
  assert(!copyCommand(value, valid, sizeof(value)));
  assert(copyCommand(value, nullptr, 0) && !value[0]);

  int a, b;
  UploadSession s;
  assert(!s.canCommit(&a, 0));
  s.owner = &a;
  s.lastWrite = UINT32_MAX - 99;
  assert(!s.accepts(&b, 0, 5, 16));
  assert(s.accepts(&a, 0, 5, 16));
  s.received = 5;
  assert(!s.canCommit(&a, 0));
  assert(!s.accepts(&a, 4, 3, 16));
  assert(!s.accepts(&a, 5, 11, 16));
  assert(!s.accepts(&a, 5, SIZE_MAX, 16));
  assert(s.accepts(&a, 5, 0, 16));
  s.complete = true;
  assert(!s.accepts(&a, 5, 1, 16));
  assert(!s.canCommit(&b, 0));
  assert(s.canCommit(&a, 29899));
  assert(!s.canCommit(&a, 29900));
  s = UploadSession();
  assert(!s.canCommit(&a, 30000));
  puts("Recovery tests passed");
}
