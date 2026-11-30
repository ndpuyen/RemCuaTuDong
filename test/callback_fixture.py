"""Exercise the delivered MQTT callback with host doubles and the real motion model."""
from pathlib import Path
import re


def write_fixture(root: Path, output: Path) -> Path:
    source = (root / "src/main.cpp").read_text(encoding="utf-8")

    def function(signature):
        start = source.index(signature)
        end = source.index("\n}\n", start) + 3
        return source[start:end]

    constants = "\n".join(re.findall(r'^const char\* MQTT_TOPIC_\w+ = .*?;', source, re.M))
    callback = function("void mqttCallback(")
    code = r'''
#include <cassert>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <string>
#include <utility>
#include <vector>
#include "CurtainMotion.h"
#include "LightHold.h"

using byte = unsigned char;
uint32_t fakeNow = 100;
uint32_t millis() { return fakeNow; }
struct String {
  std::string value;
  void reserve(unsigned n) { value.reserve(n); }
  String& operator+=(char ch) { value += ch; return *this; }
  void trim() {
    auto first = value.find_first_not_of(" \r\n\t");
    value = first == std::string::npos ? "" : value.substr(first, value.find_last_not_of(" \r\n\t") - first + 1);
  }
  void toUpperCase() { for (char& ch : value) ch = static_cast<char>(std::toupper(static_cast<unsigned char>(ch))); }
  unsigned length() const { return static_cast<unsigned>(value.size()); }
  const char* c_str() const { return value.c_str(); }
  bool operator==(const char* rhs) const { return value == rhs; }
};
struct Log {
  template<class T> void print(const T&) {}
  template<class T> void println(const T&) {}
  void flush() {}
} logSerial;
struct Broker {
  bool online = true;
  std::vector<std::pair<std::string, std::string>> sent;
  bool connected() const { return online; }
  bool publish(const char* topic, const char* payload, bool) {
    sent.emplace_back(topic, payload); return online;
  }
} mqttClient;
#ifndef TEST_DEMO_AUTO_LIMITS
#define TEST_DEMO_AUTO_LIMITS 0
#endif
constexpr bool DEMO_AUTO_LIMITS = TEST_DEMO_AUTO_LIMITS != 0;
CurtainMotion motion(DEMO_AUTO_LIMITS);
LightHold lightHold(1400, 2200, 3000);
DebouncedInput limitOpen, limitClosed;
bool daNhanHeartbeat = false;
unsigned long lanNhanHeartbeatCuoi = 0;
const unsigned long CONTROLLER_TIMEOUT_MS = 7000;
bool safetyDirty = true, statusDirty = true, jamEventDirty = true;
int doMoRem = 100;
void syncMotion() { doMoRem = motion.position(); }
bool openLimitActive();
bool closedLimitActive();
void serviceSafety() {
  motion.tick(millis(), openLimitActive(), closedLimitActive());
  syncMotion();
}
'''
    code += constants + "\n"
    for signature in ["bool openLimitActive(", "bool closedLimitActive(",
                      "bool nodeRedDangHoatDong(", "void datDoMoRem(", "void resetJam(",
                      "void publishCurtainStatus(", "void publishSafetyStatus("]:
        code += function(signature) + "\n"
    code += callback
    code += r'''
void send(const char* topic, const char* payload) {
  mqttCallback(const_cast<char*>(topic), reinterpret_cast<byte*>(const_cast<char*>(payload)),
               static_cast<unsigned>(std::strlen(payload)));
}
int count(const char* topic) {
  int n = 0;
  for (const auto& message : mqttClient.sent) if (message.first == topic) ++n;
  return n;
}
std::string last(const char* topic) {
  for (auto it = mqttClient.sent.rbegin(); it != mqttClient.sent.rend(); ++it)
    if (it->first == topic) return it->second;
  return "";
}
void require(const std::string& payload, const char* field) {
  assert(payload.find(field) != std::string::npos);
}
int main() {
  if (DEMO_AUTO_LIMITS) {
    motion.begin(100);
    // Old switch positions must not affect this hands-free demo.
    limitOpen.begin(true, 0);
    limitClosed.begin(true, 0);
    send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
    require(last(MQTT_TOPIC_STATE), "\"limit_open\":true");
    require(last(MQTT_TOPIC_STATE), "\"limit_closed\":false");
    for (const auto& target : std::vector<std::pair<const char*, int>>{
        {"CLOSE", 0}, {"SET:50", 50}, {"OPEN", 100}, {"SET:50", 50}, {"CLOSE", 0}}) {
      send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
      send(MQTT_TOPIC_COMMAND, target.first);
      assert(motion.moving());
      fakeNow += 40;
      serviceSafety();
      safetyDirty = true;
      publishSafetyStatus();
      require(last(MQTT_TOPIC_STATE), "\"moving\":true");
      require(last(MQTT_TOPIC_STATE), "\"limit_open\":false");
      require(last(MQTT_TOPIC_STATE), "\"limit_closed\":false");
      for (int step = 0; step < 100; ++step) {
        fakeNow += 40;
        serviceSafety();
      }
      send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
      publishCurtainStatus();
      assert(!motion.moving() && !motion.jammed() && motion.position() == target.second);
      assert(last(MQTT_TOPIC_POSITION) == std::to_string(target.second));
      assert(last(MQTT_TOPIC_STATUS) == curtainStatus(target.second));
      require(last(MQTT_TOPIC_STATE), "\"moving\":false");
      require(last(MQTT_TOPIC_STATE), "\"jammed\":false");
      assert(last(MQTT_TOPIC_LIMIT_OPEN) == (target.second == 100 ? "1" : "0"));
      assert(last(MQTT_TOPIC_LIMIT_CLOSED) == (target.second == 0 ? "1" : "0"));
    }
    puts("PASS: real demo callback -> servo model -> complete MQTT endpoint feedback, switches ignored");
    motion.begin(50, CurtainMotion::INTERRUPTED);
    send(MQTT_TOPIC_COMMAND, "OPEN");
    assert(motion.jammed() && !motion.moving());
    send(MQTT_TOPIC_RESET, "RESET_JAM");
    assert(!motion.jammed() && motion.awaitingCommand() && !motion.moving());
    fakeNow += 1000;
    serviceSafety();
    assert(motion.awaitingCommand() && motion.position() == 50);
    send(MQTT_TOPIC_COMMAND, "OPEN");
    fakeNow += 2000;
    serviceSafety();
    assert(motion.position() == 100 && !motion.moving());
    puts("PASS: demo MQTT commands preserve fault lock and reset requires a fresh command");
    return 0;
  }
  motion.begin(100);
  limitOpen.begin(false, 0);
  limitClosed.begin(false, 0);
  send(MQTT_TOPIC_COMMAND, "CLOSE");
  assert(!motion.moving()); // no controller heartbeat
  send(MQTT_TOPIC_HEARTBEAT, "  alive  ");
  assert(daNhanHeartbeat && lanNhanHeartbeatCuoi == fakeNow);
  assert(count(MQTT_TOPIC_STATE) == 1 && count(MQTT_TOPIC_JAM) == 1);
  fakeNow = 200;
  send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
  assert(count(MQTT_TOPIC_STATE) == 2 && count(MQTT_TOPIC_JAM) == 1);
  require(last(MQTT_TOPIC_STATE), "\"jammed\":false");
  puts("PASS: heartbeat refreshes the complete safety snapshot without repeating jam events");

  send(MQTT_TOPIC_COMMAND, "CLOSE");
  assert(motion.moving() && motion.target() == 0);
  fakeNow = 1000;
  send(MQTT_TOPIC_COMMAND, "CLOSE");
  fakeNow = 8199;
  send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
  assert(!motion.jammed());
  fakeNow = 8200;
  send(MQTT_TOPIC_COMMAND, "SET:50"); // expired deadline is checked before any retarget
  assert(motion.jammed() && !motion.moving());
  send(MQTT_TOPIC_COMMAND, "OPEN");
  assert(motion.jammed() && !motion.moving());
  puts("PASS: real callback blocks commands during jam and cannot postpone the endpoint timeout");

  send(MQTT_TOPIC_RESET, "RESET_JAM");
  assert(!motion.jammed() && motion.awaitingCommand() && !motion.moving());
  publishSafetyStatus();
  assert(last(MQTT_TOPIC_JAM) == "CLEARED");
  require(last(MQTT_TOPIC_STATE), "\"status\":\"STOPPED\"");
  require(last(MQTT_TOPIC_STATE), "\"awaiting_command\":true");
  fakeNow += 20000;
  serviceSafety();
  assert(motion.awaitingCommand() && !motion.moving());
  send(MQTT_TOPIC_COMMAND, "SET:50");
  assert(motion.awaitingCommand()); // stale heartbeat
  send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
  send(MQTT_TOPIC_COMMAND, "SET:50");
  assert(motion.moving() && !motion.awaitingCommand() && motion.target() == 50);
  fakeNow += 2000;
  serviceSafety();
  assert(motion.position() == 50 && !motion.moving() && !motion.jammed());
  puts("PASS: reset stops/cancels, waits, and requires a new valid MQTT command and live heartbeat");

  send(MQTT_TOPIC_COMMAND, "OPEN");
  assert(motion.moving());
  fakeNow += 400;
  send(MQTT_TOPIC_RESET, "RESET_JAM");
  const int stopped = motion.position();
  fakeNow += 10000;
  serviceSafety();
  assert(!motion.moving() && motion.awaitingCommand() && motion.position() == stopped);
  puts("PASS: reset during an otherwise healthy movement cancels the old target");

  send(MQTT_TOPIC_RESET, "RESET_JAM"); // no fresh heartbeat
  assert(motion.awaitingCommand());
  send(MQTT_TOPIC_HEARTBEAT, "ALIVE");
  const int snapshotCount = count(MQTT_TOPIC_STATE);
  byte embedded[] = {'A','L','I','V','E',0,'X'};
  fakeNow += 50;
  const auto previousHeartbeat = lanNhanHeartbeatCuoi;
  mqttCallback(const_cast<char*>(MQTT_TOPIC_HEARTBEAT), embedded, sizeof(embedded));
  assert(lanNhanHeartbeatCuoi == previousHeartbeat && count(MQTT_TOPIC_STATE) == snapshotCount);
  send(MQTT_TOPIC_COMMAND, "SET:101");
  send(MQTT_TOPIC_COMMAND, "SET:-1");
  send(MQTT_TOPIC_COMMAND, "50");
  send("remcuatudong/unknown", "OPEN");
  assert(motion.awaitingCommand() && !motion.moving());
  puts("PASS: malformed/unknown commands cannot release the reset lock");
  puts("ALL CALLBACK TESTS PASSED (host doubles; no ESP32 or broker runtime)");
}
'''
    output.mkdir(parents=True, exist_ok=True)
    result = output / "mqtt_callback_test.cpp"
    result.write_text(code, encoding="utf-8")
    return result
