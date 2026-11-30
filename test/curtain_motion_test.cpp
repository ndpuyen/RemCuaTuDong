#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "../include/CurtainMotion.h"
#include "../include/LightHold.h"

int main() {
  CurtainMotion m;
  // Full close: source switch does not stop departing; only target confirms.
  m.begin(100);
  assert(m.request(0, 100, true, false));
  assert(m.moving());
  m.tick(2100, false, false);
  assert(m.position() == 50 && m.moving());
  m.tick(4100, false, false);
  assert(m.position() == 0 && m.moving()); // model at zero is NOT an endpoint ACK
  assert(std::strcmp(m.status(), "MOVING_CLOSE") == 0);
  m.tick(4200, false, true);
  assert(!m.moving() && !m.jammed() && m.position() == 0);
  assert(std::strcmp(m.status(), "CLOSED") == 0);
  // Reverse, including the initially pressed close switch.
  assert(m.request(100, 5000, false, true));
  m.tick(7000, false, false);
  assert(m.position() == 50 && m.moving());
  m.tick(9000, true, false);
  assert(m.position() == 100 && !m.moving());
  puts("PASS: both endpoints, direction and switch confirmation");

  // Same-target retries never extend the original 8-second timeout.
  m.begin(100);
  assert(m.request(0, 100, false, false));
  for (uint32_t now = 1100; now < 8100; now += 1000) {
    assert(m.request(0, now, false, false));
    assert(m.moving());
  }
  assert(!m.request(0, 8100, false, false));
  assert(m.jammed() && !m.moving());
  assert(m.fault() == CurtainMotion::ENDPOINT_TIMEOUT);
  assert(m.target() == m.position());
  // Every valid manual/auto target is locked; activating a switch cannot clear.
  const auto jamRevision = m.revision();
  for (int target : {0, 50, 100}) assert(!m.request(target, 8200, false, false));
  m.tick(20000, false, true);
  assert(m.jammed() && m.revision() == jamRevision);
  puts("PASS: timeout, repeated commands and latched jam lock");

  const int stoppedPosition = m.position();
  assert(m.reset(false, false));
  assert(!m.jammed() && !m.moving() && m.awaitingCommand());
  assert(m.target() == stoppedPosition);
  m.tick(50000, false, false);
  assert(m.position() == stoppedPosition && m.awaitingCommand());
  assert(std::strcmp(m.status(), "STOPPED") == 0);
  assert(m.request(50, 51000, false, false));
  m.tick(53000, false, false);
  assert(m.position() == 50 && !m.moving() && !m.awaitingCommand());
  m.tick(100000, false, false);
  assert(!m.jammed()); // intermediate targets never wait for switches
  puts("PASS: reset cancels target, fresh request required, 50% model completion");

  // Reset while still moving must stop/cancel even without an existing fault.
  m.begin(100);
  assert(m.request(0, 100, false, false));
  m.tick(1100, false, false);
  assert(m.position() == 75);
  assert(m.reset(false, false));
  m.tick(20100, false, false);
  assert(m.position() == 75 && m.target() == 75 && !m.moving());
  assert(m.awaitingCommand());
  // Return to the stopped model position itself is a valid new request.
  assert(m.request(75, 21000, false, false));
  assert(!m.awaitingCommand());
  puts("PASS: reset during travel and no automatic resume");

  m.begin(50);
  m.tick(100, true, true);
  assert(m.jammed() && m.fault() == CurtainMotion::LIMIT_CONFLICT);
  assert(!m.reset(true, true));
  assert(m.jammed());
  assert(m.reset(true, false));
  assert(!m.moving() && m.awaitingCommand());
  // Power-loss recovery begins locked and rejects all movement.
  m.begin(50, CurtainMotion::INTERRUPTED);
  assert(!m.request(100, 100, false, false));
  assert(m.reset(false, false));
  assert(m.request(100, 100, false, false));
  m.tick(2100, true, false);
  assert(m.position() == 100 && !m.moving());
  m.begin(50, CurtainMotion::STORAGE);
  assert(m.jammed());
  puts("PASS: conflicting switches and persistent-lock startup");

  // 0 -> 50 -> 100 -> 50 -> 0, including a retarget mid-travel.
  m.begin(0);
  assert(m.request(50, 100, false, true));
  m.tick(2100, false, false);
  assert(m.position() == 50 && !m.moving());
  assert(m.request(100, 3000, false, false));
  m.tick(5000, true, false);
  assert(!m.moving() && m.position() == 100);
  assert(m.request(50, 6000, true, false));
  m.tick(8000, false, false);
  assert(!m.moving() && m.position() == 50);
  assert(m.request(0, 9000, false, false));
  m.tick(11000, false, true);
  assert(!m.moving() && m.position() == 0);
  assert(m.request(100, 12000, false, true));
  m.tick(13000, false, false);
  assert(m.position() == 25);
  assert(m.request(50, 13000, false, false));
  m.tick(14000, false, false);
  assert(m.position() == 50 && !m.moving());
  assert(!m.request(-1, 14000, false, false));
  assert(!m.request(101, 14000, false, false));
  puts("PASS: bidirectional percentage sequence, retarget and invalid input");

  // A new/different target cannot bypass an already expired endpoint deadline.
  m.begin(0);
  assert(m.request(100, 100, false, false));
  assert(!m.request(50, 8100, false, false));
  assert(m.jammed());
  // uint32 wrap at ~49.7 days must not change either timer.
  const uint32_t nearWrap = 0xFFFFFF00u;
  m.begin(0);
  assert(m.request(100, nearWrap, false, false));
  m.tick(nearWrap + 7999u, false, false);
  assert(!m.jammed());
  m.tick(nearWrap + 8000u, false, false);
  assert(m.jammed());
  m.begin(0);
  assert(m.request(50, nearWrap, false, false));
  m.tick(nearWrap + 1999u, false, false);
  assert(m.moving() && m.position() == 49);
  m.tick(nearWrap + 2000u, false, false);
  assert(!m.moving() && m.position() == 50);
  puts("PASS: deadline checked before new target and millis rollover");

  DebouncedInput input;
  input.begin(false, 0);
  assert(!input.update(true, 10));
  assert(!input.update(false, 20));
  assert(!input.update(true, 30));
  assert(!input.update(true, 59));
  assert(input.update(true, 60) && input.active());
  assert(!input.update(true, 100)); // held button is not a second reset edge
  input.begin(true, nearWrap); // holding reset at boot must not be a new edge
  assert(!input.update(true, nearWrap + 100u));
  assert(!input.update(false, nearWrap + 101u));
  assert(input.update(false, nearWrap + 131u) && !input.active());
  puts("PASS: switch debounce, held reset and rollover");
  puts("ALL MOTION TESTS PASSED (host logic, not live Wokwi evidence)");
}
