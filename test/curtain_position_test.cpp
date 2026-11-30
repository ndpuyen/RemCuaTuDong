#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "../include/CurtainPosition.h"
#include "../include/LightHold.h"

int main() {
  assert(parseCurtainCommand("OPEN") == 100);
  assert(parseCurtainCommand("CLOSE") == 0);
  assert(parseCurtainCommand("SET:0") == 0);
  assert(parseCurtainCommand("SET:50") == 50);
  assert(parseCurtainCommand("SET:100") == 100);
  for (const char* invalid : {"", "50", "SET:", "SET:-1", "SET:101",
                             "SET:50.0", "SET:50x", "SET: 50", "SET:99999999"})
    assert(parseCurtainCommand(invalid) == -1);
  assert(curtainAngle(0) == 90);
  assert(curtainAngle(50) == 45);
  assert(curtainAngle(100) == 0);
  for (int p = 0; p <= 100; ++p) {
    assert(curtainAngle(p) >= 0 && curtainAngle(p) <= 90);
    if (p) assert(curtainAngle(p) <= curtainAngle(p - 1));
  }
  assert(strcmp(curtainStatus(50), "PARTIAL") == 0);
  LightHold hold(1400, 2200, 3000);
  // Half-open must be able to reach BOTH endpoints after fallback.
  assert(hold.updatePosition(1400, 50, 1000) == -1);
  assert(hold.updatePosition(1400, 50, 3999) == -1);
  assert(hold.updatePosition(1400, 50, 4000) == 0);
  assert(hold.updatePosition(2200, 50, 5000) == -1);
  assert(hold.updatePosition(2200, 50, 8000) == 1);
  assert(hold.updatePosition(1400, 50, 9000) == -1);
  assert(hold.updatePosition(1800, 50, 11000) == -1);
  assert(hold.updatePosition(1400, 50, 12000) == -1);
  assert(hold.updatePosition(1400, 50, 14999) == -1);
  assert(hold.updatePosition(1400, 50, 15000) == 0);
  // millis() rollover must not bypass the hold.
  assert(hold.updatePosition(2200, 50, 0xFFFFFF00u) == -1);
  assert(hold.updatePosition(2200, 50, 0xFFFFFF00u + 2999u) == -1);
  assert(hold.updatePosition(2200, 50, 0xFFFFFF00u + 3000u) == 1);
  puts("PASS: command validation, 0/50/100 angle mapping, partial fallback and millis rollover");
}
