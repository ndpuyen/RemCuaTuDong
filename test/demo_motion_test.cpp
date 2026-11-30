#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "CurtainMotion.h"

// Use the same endpoint feedback as the demo firmware. No hardware switches.
static bool request(CurtainMotion& m, int target, uint32_t now) {
  return m.request(target, now, m.position() == 100, m.position() == 0);
}
static void tick(CurtainMotion& m, uint32_t now) {
  m.tick(now, m.position() == 100, m.position() == 0);
}

int main() {
  CurtainMotion m(true);
  m.begin(100);
  uint32_t now = 100;
  // Full travel, intermediate targets, both directions, repeated endpoints.
  for (int target : {0, 50, 100, 50, 0, 100, 100, 0, 0}) {
    const int start = m.position();
    const int distance = target > start ? target - start : start - target;
    assert(request(m, target, now));
    for (int step = 1; step <= distance; ++step) {
      now += CurtainMotion::STEP_MS;
      tick(m, now);
      assert(!m.jammed());
      assert(m.moving() == (step < distance));
      if (step < distance) assert(m.position() > 0 && m.position() < 100);
      // A same-target retry must not restart the travel time.
      assert(request(m, target, now));
    }
    assert(!m.moving() && m.position() == target && m.target() == target);
    assert(std::strcmp(m.status(), curtainStatus(target)) == 0);
    now += 10000;
    tick(m, now);
    assert(!m.jammed() && !m.moving());
  }
  puts("PASS: demo 0/50/100 in both directions, automatic endpoint ACK, retries and idle");

  m.begin(0);
  assert(request(m, 100, 0));
  tick(m, 1000);
  assert(m.position() == 25);
  assert(request(m, 0, 1000));
  tick(m, 2000);
  assert(m.position() == 0 && !m.moving() && !m.jammed());
  assert(request(m, 100, 2100));
  tick(m, 3100);
  const int stopped = m.position();
  assert(m.reset(false, false));
  tick(m, 20000);
  assert(!m.moving() && m.position() == stopped && m.awaitingCommand());
  assert(request(m, 100, 20000));
  tick(m, 23000);
  assert(m.position() == 100 && !m.moving());
  puts("PASS: demo reversal, reset cancels travel and waits for a fresh command");

  m.begin(50, CurtainMotion::INTERRUPTED);
  assert(!request(m, 0, 0));
  tick(m, 4000);
  assert(m.jammed() && m.position() == 50);
  assert(m.reset(false, false));
  assert(request(m, 0, 5000));
  tick(m, 7000);
  assert(m.position() == 0 && !m.jammed() && !m.moving());
  // A stalled service loop must still respect the original endpoint deadline.
  assert(request(m, 100, 8000));
  tick(m, 16000);
  assert(m.fault() == CurtainMotion::ENDPOINT_TIMEOUT);
  assert(!request(m, 50, 17000));
  puts("PASS: demo preserves persistent fault lock and endpoint deadline");

  const uint32_t nearWrap = 0xFFFFFF00u;
  m.begin(0);
  assert(request(m, 100, nearWrap));
  tick(m, nearWrap + 2000u);
  assert(m.position() == 50 && m.moving());
  tick(m, nearWrap + 4000u);
  assert(m.position() == 100 && !m.moving() && !m.jammed());
  // Default hardware mode must continue waiting for real endpoint confirmation.
  CurtainMotion hardware;
  hardware.begin(0);
  assert(hardware.request(100, 0, false, false));
  hardware.tick(4000, false, false);
  assert(hardware.position() == 100 && hardware.moving());
  hardware.tick(8000, false, false);
  assert(hardware.fault() == CurtainMotion::ENDPOINT_TIMEOUT);
  puts("PASS: demo millis rollover; physical-switch mode still requires confirmation");
}
