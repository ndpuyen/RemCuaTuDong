#include <Arduino.h>
#include <ESP32Servo.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include <DHTesp.h>
#include <Preferences.h>
#include <math.h>
#include "LightHold.h"
#include "CurtainPosition.h"
#include "CurtainMotion.h"

#ifndef CURTAIN_DEMO_AUTO_LIMITS
#define CURTAIN_DEMO_AUTO_LIMITS 0
#endif
constexpr bool DEMO_AUTO_LIMITS = CURTAIN_DEMO_AUTO_LIMITS != 0;

const int LDR_PIN = 34;
const int SERVO_PIN = 18;
const int DHT_PIN = 21;
const int FAULT_SWITCH_PIN = 27; // Wokwi switch only; LOW simulates failed LDR read
const int LIMIT_OPEN_PIN = 32;
const int LIMIT_CLOSED_PIN = 33;
const int RESET_JAM_PIN = 25;

// Trên Wokwi: giá trị ADC càng thấp thì ánh sáng càng mạnh
const int NGUONG_DONG = 1400;
const int NGUONG_MO = 2200;

const char* WIFI_SSID = "Wokwi-GUEST";
const char* WIFI_PASSWORD = "";
const int WIFI_CHANNEL = 6;

const char* MQTT_BROKER = "broker.hivemq.com";
const int MQTT_PORT = 1883;
const char* MQTT_TOPIC_LIGHT = "remcuatudong/sensor/light";
const char* MQTT_TOPIC_COMMAND = "remcuatudong/command";
const char* MQTT_TOPIC_STATUS = "remcuatudong/status";
const char* MQTT_TOPIC_POSITION = "remcuatudong/position";
const char* MQTT_TOPIC_TEMPERATURE = "remcuatudong/sensor/temperature";
const char* MQTT_TOPIC_HUMIDITY = "remcuatudong/sensor/humidity";
const char* MQTT_TOPIC_HEARTBEAT = "remcuatudong/controller/heartbeat";
const char* MQTT_TOPIC_AVAILABILITY = "remcuatudong/availability";
const char* MQTT_TOPIC_FAULT = "remcuatudong/event/fault";
const char* MQTT_TOPIC_JAM = "remcuatudong/event/jam";
const char* MQTT_TOPIC_RESET = "remcuatudong/command/reset";
const char* MQTT_TOPIC_LIMIT_OPEN = "remcuatudong/limit/open";
const char* MQTT_TOPIC_LIMIT_CLOSED = "remcuatudong/limit/closed";
const char* MQTT_TOPIC_STATE = "remcuatudong/state";

const bool NODE_RED_MODE = true;
const unsigned long SENSOR_INTERVAL_MS = 1000;
const unsigned long DHT_INTERVAL_MS = 5000;
const unsigned long CONTROLLER_TIMEOUT_MS = 7000;
const int ADC_LOG_MIN_CHANGE = 20;
const unsigned long ADC_LOG_MAX_INTERVAL_MS = 5000;
const unsigned long WIFI_RETRY_INTERVAL_MS = 10000;
const unsigned long MQTT_RETRY_INTERVAL_MS = 5000;

Servo remServo;
DHTesp dhtSensor;
Preferences curtainPreferences;
HardwareSerial logSerial(2);
int doMoRem = 100; // Servo model; physical endpoint confirmation only outside demo mode.
bool coBoNhoTrangThai = false;
bool loiLdrGiaLap = false;
LightHold lightHold(NGUONG_DONG, NGUONG_MO, 3000);
CurtainMotion motion(DEMO_AUTO_LIMITS);
DebouncedInput limitOpen, limitClosed, resetButton;
uint32_t handledMotionRevision = 0;
unsigned long lastStatePublish = 0;
bool statusDirty = true, safetyDirty = true, jamEventDirty = true;
bool previousJam = false;
int lastServoAngle = -1;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

unsigned long lanDocCamBienCuoi = 0;
unsigned long lanDocDhtCuoi = 0;
unsigned long lanLogAdcCuoi = 0;
unsigned long lanThuWiFiCuoi = 0;
unsigned long lanThuMqttCuoi = 0;
int adcLogCuoi = -1;
bool wifiDangKetNoi = false;
bool wifiDaThongBaoKetNoi = false;
bool daNhanHeartbeat = false;
unsigned long lanNhanHeartbeatCuoi = 0;
bool cheDoCucBoTruoc = true;

bool openLimitActive() {
  return DEMO_AUTO_LIMITS ? motion.position() == 100 : limitOpen.active();
}

bool closedLimitActive() {
  return DEMO_AUTO_LIMITS ? motion.position() == 0 : limitClosed.active();
}

bool nodeRedDangHoatDong() {
  return mqttClient.connected() && daNhanHeartbeat &&
         millis() - lanNhanHeartbeatCuoi <= CONTROLLER_TIMEOUT_MS;
}

bool saveMotionState() {
  if (!coBoNhoTrangThai) return false;
  // Record intent BEFORE applying PWM. Power loss during motion boots locked.
  if (motion.moving()) return curtainPreferences.putBool("moving", true) != 0;
  // Set the lock first, and clear it last, so an interrupted write fails safe.
  if (motion.jammed() && curtainPreferences.putBool("jammed", true) == 0) return false;
  if (curtainPreferences.putInt("position", motion.position()) == 0) return false;
  if (curtainPreferences.putBool("awaiting", motion.awaitingCommand()) == 0) return false;
  if (curtainPreferences.putBool("moving", false) == 0) return false;
  return motion.jammed() || curtainPreferences.putBool("jammed", false) != 0;
}

void syncMotion() {
  // Stop output before flash/network work on faults. Hardware mode also stops
  // at limits; demo mode holds PWM so the SG90 reaches its exact final angle.
  if (motion.jammed() || motion.awaitingCommand() ||
      (!DEMO_AUTO_LIMITS && !motion.moving() && (motion.position() == 0 || motion.position() == 100))) {
    if (remServo.attached()) remServo.detach();
    lastServoAngle = -1;
  }
  if (handledMotionRevision != motion.revision()) {
    if (!saveMotionState()) {
      motion.latchFault(CurtainMotion::STORAGE);
      logSerial.println("NVS: LOI LUU - KHOA CHUYEN DONG");
    }
    handledMotionRevision = motion.revision();
    lightHold.cancel();
    statusDirty = safetyDirty = true;
    if (previousJam != motion.jammed()) jamEventDirty = true;
    previousJam = motion.jammed();
    logSerial.printf("REM: %s | position=%d target=%d | fault=%s | cho_lenh_moi=%d\n",
                     motion.status(), motion.position(), motion.target(), motion.faultName(),
                     motion.awaitingCommand());
  }
  if (doMoRem != motion.position()) {
    doMoRem = motion.position();
    statusDirty = safetyDirty = true;
  }
  // Detaching stops PWM; no queued angle remains to resume after a reset.
  // A positional SG90 is a simulation, not a brake for a real curtain motor.
  const bool shouldDrive = !motion.jammed() && !motion.awaitingCommand() &&
      (DEMO_AUTO_LIMITS || motion.moving() || (motion.position() > 0 && motion.position() < 100));
  if (!shouldDrive) {
    if (remServo.attached()) remServo.detach();
    lastServoAngle = -1;
  } else {
    if (!remServo.attached()) {
      remServo.attach(SERVO_PIN, 500, 2400);
      lastServoAngle = -1;
    }
    const int angle = curtainAngle(motion.position());
    if (angle != lastServoAngle) {
      remServo.write(angle);
      lastServoAngle = angle;
    }
  }
}

void resetJam() {
  const bool cleared = motion.reset(openLimitActive(), closedLimitActive());
  lightHold.cancel();
  jamEventDirty = true;
  syncMotion();
  logSerial.println(cleared && !motion.jammed() ?
      "RESET: CLEARED - DA DUNG, HUY DICH CU, CHO LENH MQTT MOI" :
      "RESET: TU CHOI - KIEM TRA HAI HANH TRINH/NVS");
}

void serviceSafety() {
  const uint32_t now = millis();
  if (!DEMO_AUTO_LIMITS) {
    if (limitOpen.update(digitalRead(LIMIT_OPEN_PIN) == LOW, now)) statusDirty = safetyDirty = true;
    if (limitClosed.update(digitalRead(LIMIT_CLOSED_PIN) == LOW, now)) statusDirty = safetyDirty = true;
  }
  motion.tick(now, openLimitActive(), closedLimitActive());
  // A held button at boot is not a reset. Release then press for a fresh edge.
  if (resetButton.update(digitalRead(RESET_JAM_PIN) == LOW, now) && resetButton.active()) resetJam();
  syncMotion();
}

void datDoMoRem(int percent) {
  const bool accepted = motion.request(percent, millis(), openLimitActive(), closedLimitActive());
  if (!accepted) logSerial.println("BO QUA LENH: KHOA KET HOAC PHAN TRAM SAI");
  syncMotion();
  statusDirty = safetyDirty = true;
}

void moRem() { datDoMoRem(100); }
void dongRem() { datDoMoRem(0); }

void publishFaultEvent() {
  if (!mqttClient.connected()) return;
  const char* payload = loiLdrGiaLap ? "LDR_SIM_FAULT_ON" : "LDR_SIM_FAULT_OFF";
  if (!mqttClient.publish(MQTT_TOPIC_FAULT, payload, true)) {
    logSerial.println("MQTT: GUI SU KIEN LOI GIA LAP THAT BAI");
  }
}

void updateFaultSwitch() {
  const bool fault = digitalRead(FAULT_SWITCH_PIN) == LOW;
  if (fault == loiLdrGiaLap) return;
  loiLdrGiaLap = fault;
  lightHold.cancel();
  logSerial.println(fault ? "LOI GIA LAP LDR: BAT - BO QUA ADC, GIU LENH SERVO" :
                            "LOI GIA LAP LDR: TAT - DOC ADC TRO LAI");
  publishFaultEvent();
}

void publishCurtainStatus() {
  if (!mqttClient.connected()) {
    return;
  }

  char position[4];
  snprintf(position, sizeof(position), "%d", doMoRem);
  const bool sentPosition = mqttClient.publish(MQTT_TOPIC_POSITION, position, true);
  if (!sentPosition) {
    logSerial.println("MQTT: GUI PHAN TRAM THAT BAI");
  }
  const bool sentStatus = mqttClient.publish(MQTT_TOPIC_STATUS, motion.status(), true);
  if (!sentStatus) {
    logSerial.println("MQTT: GUI TRANG THAI THAT BAI");
  }
  statusDirty = !(sentPosition && sentStatus);
}

void publishSafetyStatus() {
  if (!mqttClient.connected()) return;
  if (jamEventDirty && mqttClient.publish(MQTT_TOPIC_JAM, motion.jammed() ? "JAMMED" : "CLEARED", true)) {
    jamEventDirty = false;
  }
  if (!safetyDirty) return;
  bool sent = mqttClient.publish(MQTT_TOPIC_LIMIT_OPEN, openLimitActive() ? "1" : "0", true);
  sent = mqttClient.publish(MQTT_TOPIC_LIMIT_CLOSED, closedLimitActive() ? "1" : "0", true) && sent;
  char payload[320];
  snprintf(payload, sizeof(payload),
      "{\"position\":%d,\"target\":%d,\"status\":\"%s\",\"moving\":%s,\"jammed\":%s,"
      "\"awaiting_command\":%s,\"limit_open\":%s,\"limit_closed\":%s,\"fault\":\"%s\"}",
      motion.position(), motion.target(), motion.status(), motion.moving() ? "true" : "false",
      motion.jammed() ? "true" : "false", motion.awaitingCommand() ? "true" : "false",
      openLimitActive() ? "true" : "false", closedLimitActive() ? "true" : "false", motion.faultName());
  sent = mqttClient.publish(MQTT_TOPIC_STATE, payload, true) && sent;
  safetyDirty = !sent;
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  serviceSafety();
  if (length > 32) {
    logSerial.println("LENH MQTT QUA DAI, BO QUA");
    return;
  }
  String lenh;
  lenh.reserve(length + 1);
  for (unsigned int i = 0; i < length; i++) {
    lenh += static_cast<char>(payload[i]);
  }
  lenh.trim();
  lenh.toUpperCase();
  if (lenh.length() != strlen(lenh.c_str())) return;

  if (strcmp(topic, MQTT_TOPIC_HEARTBEAT) == 0) {
    if (lenh == "ALIVE") {
      bool daHoatDong = nodeRedDangHoatDong();
      daNhanHeartbeat = true;
      lanNhanHeartbeatCuoi = millis();
      if (!daHoatDong) {
        logSerial.println("NODE-RED: DA HOAT DONG LAI");
        publishCurtainStatus();
      }
      // Reply even when only the controller has restarted. Keep jam events
      // change-driven; periodic state snapshots must not become new alerts.
      safetyDirty = true;
      publishSafetyStatus();
    }
    return;
  }

  logSerial.print("MQTT TOPIC: ");
  logSerial.println(topic);
  logSerial.print("NHAN LENH MQTT: ");
  logSerial.println(lenh);

  if (strcmp(topic, MQTT_TOPIC_RESET) == 0) {
    if (lenh == "RESET_JAM" && nodeRedDangHoatDong()) resetJam();
    else logSerial.println("RESET MQTT: CAN RESET_JAM VA HEARTBEAT HOP LE");
  } else if (strcmp(topic, MQTT_TOPIC_COMMAND) != 0) {
    logSerial.println("TOPIC MQTT KHONG HOP LE");
  } else if (!nodeRedDangHoatDong()) {
    logSerial.println("BO QUA LENH: KHONG CO HEARTBEAT NODE-RED");
  } else {
    const int percent = parseCurtainCommand(lenh.c_str());
    if (percent < 0 || lenh.length() != strlen(lenh.c_str())) {
      logSerial.println("LENH MQTT KHONG HOP LE: CAN OPEN/CLOSE HOAC SET:0..100");
    } else {
      datDoMoRem(percent);
      publishCurtainStatus();
    }
  }

  logSerial.flush();
}

void connectWiFi() {
  if (WiFi.status() == WL_CONNECTED) {
    wifiDangKetNoi = false;
    if (!wifiDaThongBaoKetNoi) {
      wifiDaThongBaoKetNoi = true;
      logSerial.println("WIFI: DA KET NOI");
      logSerial.print("WIFI IP: ");
      logSerial.println(WiFi.localIP());
      logSerial.flush();
    }
    return;
  }

  if (wifiDaThongBaoKetNoi) {
    wifiDaThongBaoKetNoi = false;
    logSerial.println("WIFI: MAT KET NOI");
    logSerial.flush();
  }

  unsigned long hienTai = millis();
  if (!wifiDangKetNoi || hienTai - lanThuWiFiCuoi >= WIFI_RETRY_INTERVAL_MS) {
    wifiDangKetNoi = true;
    lanThuWiFiCuoi = hienTai;
    logSerial.println("WIFI: DANG KET NOI");
    logSerial.flush();
    WiFi.begin(WIFI_SSID, WIFI_PASSWORD, WIFI_CHANNEL);
  }
}

void connectMQTT() {
  // Do not perform a blocking reconnect while travelling to a switch.
  if (motion.moving() || WiFi.status() != WL_CONNECTED || mqttClient.connected()) {
    return;
  }

  unsigned long hienTai = millis();
  if (lanThuMqttCuoi != 0 && hienTai - lanThuMqttCuoi < MQTT_RETRY_INTERVAL_MS) {
    return;
  }
  lanThuMqttCuoi = hienTai;

  uint64_t chipId = ESP.getEfuseMac();
  char clientId[32];
  snprintf(clientId, sizeof(clientId), "remcuatudong-%04X%08X",
           static_cast<uint16_t>(chipId >> 32),
           static_cast<uint32_t>(chipId));

  logSerial.println("MQTT: DANG KET NOI");
  if (mqttClient.connect(clientId, MQTT_TOPIC_AVAILABILITY, 0, true, "OFFLINE")) {
    daNhanHeartbeat = false;
    bool daSubscribeLenh = mqttClient.subscribe(MQTT_TOPIC_COMMAND);
    bool daSubscribeHeartbeat = mqttClient.subscribe(MQTT_TOPIC_HEARTBEAT);
    bool daSubscribeReset = mqttClient.subscribe(MQTT_TOPIC_RESET);
    if (!daSubscribeLenh || !daSubscribeHeartbeat || !daSubscribeReset) {
      logSerial.println("MQTT: SUBSCRIBE THAT BAI");
    }
    publishCurtainStatus();
    publishFaultEvent();
    jamEventDirty = safetyDirty = true;
    publishSafetyStatus();
    if (!mqttClient.publish(MQTT_TOPIC_AVAILABILITY, "ONLINE", true)) {
      logSerial.println("MQTT: GUI AVAILABILITY THAT BAI");
    }
    logSerial.println("MQTT: DA KET NOI");
    logSerial.print("TOPIC LIGHT: ");
    logSerial.println(MQTT_TOPIC_LIGHT);
    logSerial.print("TOPIC COMMAND: ");
    logSerial.println(MQTT_TOPIC_COMMAND);
    logSerial.print("TOPIC STATUS: ");
    logSerial.println(MQTT_TOPIC_STATUS);
    logSerial.print("TOPIC HEARTBEAT: ");
    logSerial.println(MQTT_TOPIC_HEARTBEAT);
  } else {
    logSerial.print("MQTT: LOI, MA = ");
    logSerial.println(mqttClient.state());
  }
  logSerial.flush();
}

bool publishLight(int adcValue) {
  if (!mqttClient.connected()) {
    return false;
  }

  char payload[12];
  snprintf(payload, sizeof(payload), "%d", adcValue);
  return mqttClient.publish(MQTT_TOPIC_LIGHT, payload);
}

void logAdc(int adcValue, bool daGui) {
  unsigned long hienTai = millis();
  bool adcThayDoiDu = adcLogCuoi < 0 || abs(adcValue - adcLogCuoi) >= ADC_LOG_MIN_CHANGE;
  bool denHanLog = hienTai - lanLogAdcCuoi >= ADC_LOG_MAX_INTERVAL_MS;

  if (adcThayDoiDu || denHanLog) {
    logSerial.print("ADC: ");
    logSerial.print(adcValue);
    logSerial.print(daGui ? " | MQTT: DA GUI" :
                    (mqttClient.connected() ? " | MQTT: GUI THAT BAI" : " | MQTT: OFFLINE"));
    logSerial.println(nodeRedDangHoatDong() ? " | NODE-RED" : " | CUC BO");
    logSerial.flush();
    adcLogCuoi = adcValue;
    lanLogAdcCuoi = hienTai;
  }
}

void docDht22() {
  TempAndHumidity giaTri = dhtSensor.getTempAndHumidity();
  if (isnan(giaTri.temperature) || isnan(giaTri.humidity)) {
    logSerial.println("DHT22: LOI DOC CAM BIEN");
    return;
  }

  logSerial.print("DHT22: ");
  logSerial.print(giaTri.temperature, 1);
  logSerial.print(" C | ");
  logSerial.print(giaTri.humidity, 1);
  logSerial.println(" %");

  if (mqttClient.connected()) {
    char payload[16];
    snprintf(payload, sizeof(payload), "%.1f", giaTri.temperature);
    bool daGuiNhietDo = mqttClient.publish(MQTT_TOPIC_TEMPERATURE, payload);
    snprintf(payload, sizeof(payload), "%.1f", giaTri.humidity);
    bool daGuiDoAm = mqttClient.publish(MQTT_TOPIC_HUMIDITY, payload);
    if (!daGuiNhietDo || !daGuiDoAm) {
      logSerial.println("DHT22: GUI MQTT THAT BAI");
    }
  }
}

void xuLyRemCucBo(int adcValue) {
  const int truoc = lightHold.candidate();
  const int lenh = lightHold.updatePosition(adcValue, doMoRem, millis());
  const int sau = lightHold.candidate();
  if (sau != truoc) {
    if (sau >= 0) logSerial.println(sau ? "LDR CUC BO: CHO MO ON DINH 3 GIAY" :
                                           "LDR CUC BO: CHO DONG ON DINH 3 GIAY");
    else if (truoc >= 0 && lenh < 0) logSerial.println("LDR CUC BO: HUY DOI TRANG THAI - ANH SANG DOI LAI");
  }
  if (lenh == 0) {
    dongRem();
    publishCurtainStatus();
  } else if (lenh == 1) {
    moRem();
    publishCurtainStatus();
  }
}

void setup() {
  logSerial.begin(115200, SERIAL_8N1, 16, 17);
  delay(500);
  logSerial.println("HE THONG REM TU DONG KHOI DONG");
  logSerial.println(NODE_RED_MODE ? "CHE DO: NODE-RED/MQTT" : "CHE DO: CUC BO");
  logSerial.println(DEMO_AUTO_LIMITS ?
      "HANH TRINH: DEMO TU DONG - KHONG CAN GAT GPIO32/33" :
      "HANH TRINH: CONG TAC GPIO32/33 - TIMEOUT 8 GIAY");

  pinMode(LDR_PIN, INPUT);
  pinMode(FAULT_SWITCH_PIN, INPUT_PULLUP);
  pinMode(LIMIT_OPEN_PIN, INPUT_PULLUP);
  pinMode(LIMIT_CLOSED_PIN, INPUT_PULLUP);
  pinMode(RESET_JAM_PIN, INPUT_PULLUP);
  limitOpen.begin(digitalRead(LIMIT_OPEN_PIN) == LOW, millis());
  limitClosed.begin(digitalRead(LIMIT_CLOSED_PIN) == LOW, millis());
  resetButton.begin(digitalRead(RESET_JAM_PIN) == LOW, millis());
  loiLdrGiaLap = digitalRead(FAULT_SWITCH_PIN) == LOW;
  dhtSensor.setup(DHT_PIN, DHTesp::DHT22);
  coBoNhoTrangThai = curtainPreferences.begin("curtain", false);
  if (!coBoNhoTrangThai) {
    logSerial.println("NVS: KHONG MO DUOC BO NHO TRANG THAI");
  }
  int anhSangKhoiDong = loiLdrGiaLap ? -1 : analogRead(LDR_PIN);
  bool coViTriLuu = coBoNhoTrangThai && curtainPreferences.isKey("position");
  bool coTrangThaiCu = coBoNhoTrangThai && curtainPreferences.isKey("open");
  int viTriLuu = coViTriLuu ? curtainPreferences.getInt("position", 100) :
      (coTrangThaiCu && !curtainPreferences.getBool("open", true) ? 0 : 100);
  if (!curtainPercentValid(viTriLuu)) {
    logSerial.println("NVS: PHAN TRAM KHONG HOP LE, MAC DINH MO 100%");
    viTriLuu = 100;
    coViTriLuu = false;
  }
  remServo.setPeriodHertz(50);
  CurtainMotion::Fault bootFault = CurtainMotion::NONE;
  if (!coBoNhoTrangThai) bootFault = CurtainMotion::STORAGE;
  else if (curtainPreferences.getBool("jammed", false) || curtainPreferences.getBool("moving", false)) {
    bootFault = CurtainMotion::INTERRUPTED;
  }
  if (!DEMO_AUTO_LIMITS) {
    if (limitOpen.active() && limitClosed.active()) bootFault = CurtainMotion::LIMIT_CONFLICT;
    else if (limitOpen.active()) viTriLuu = 100;
    else if (limitClosed.active()) viTriLuu = 0;
  }
  motion.begin(viTriLuu, bootFault);
  if (bootFault == CurtainMotion::NONE && curtainPreferences.getBool("awaiting", false)) {
    motion.reset(openLimitActive(), closedLimitActive());
  }
  doMoRem = motion.position();
  // Restore only a completed, healthy model position. Never restore a pending
  // target after power loss, or issue PWM while the persistent lock is set.
  if (!motion.jammed() && !motion.awaitingCommand() && !limitOpen.active() && !limitClosed.active()) {
    remServo.attach(SERVO_PIN, 500, 2400);
    remServo.write(curtainAngle(doMoRem));
  }
  syncMotion();
  if (loiLdrGiaLap) logSerial.println("ADC KHOI DONG: BO QUA DO LOI GIA LAP LDR");
  else {
    logSerial.print("ADC KHOI DONG: ");
    logSerial.println(anhSangKhoiDong);
  }
  logSerial.print("REM KHOI DONG: ");
  logSerial.print(doMoRem);
  logSerial.print("% | GOC=");
  logSerial.print(curtainAngle(doMoRem));
  logSerial.print(" | PHAN MEM=");
  logSerial.println(motion.status());
  if (loiLdrGiaLap) logSerial.println("LOI GIA LAP LDR: BAT - BO QUA ADC, GIU LENH SERVO");
  logSerial.println(coViTriLuu || coTrangThaiCu ? "KHOI DONG: GIU TRANG THAI NVS" :
                                    "KHOI DONG: MAC DINH OPEN, CHO ADC ON DINH 3 GIAY");

  WiFi.mode(WIFI_STA);
  mqttClient.setServer(MQTT_BROKER, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  mqttClient.setKeepAlive(15);
  mqttClient.setSocketTimeout(2);
  mqttClient.setBufferSize(768);
  connectWiFi();
  logSerial.flush();
}

void loop() {
  serviceSafety();
  updateFaultSwitch();
  connectWiFi();
  connectMQTT();
  serviceSafety();

  if (mqttClient.connected()) {
    mqttClient.loop();
  }
  serviceSafety();

  unsigned long hienTai = millis();
  if (hienTai - lanDocCamBienCuoi >= SENSOR_INTERVAL_MS) {
    lanDocCamBienCuoi = hienTai;
    int anhSang = analogRead(LDR_PIN);

    bool cheDoCucBo = !NODE_RED_MODE || !nodeRedDangHoatDong();
    if (cheDoCucBo != cheDoCucBoTruoc) {
      lightHold.cancel();
      logSerial.println(cheDoCucBo ? "DIEU KHIEN: CUC BO (MAT HEARTBEAT)" :
                                    "DIEU KHIEN: NODE-RED");
      cheDoCucBoTruoc = cheDoCucBo;
    }

    if (loiLdrGiaLap || motion.jammed() || motion.awaitingCommand() || motion.moving()) {
      // No local automatic movement while faulted, stopped, or already moving.
      // Jam/reset locks also inhibit fallback; a fresh MQTT movement is needed
      // after clearing. Never reinterpret an old LDR candidate as a new command.
      lightHold.cancel();
    } else if (cheDoCucBo) {
      xuLyRemCucBo(anhSang);
    }
    if (!loiLdrGiaLap) logAdc(anhSang, publishLight(anhSang));
  }

  if (hienTai - lanDocDhtCuoi >= DHT_INTERVAL_MS) {
    lanDocDhtCuoi = hienTai;
    docDht22();
  }
  if (hienTai - lastStatePublish >= 500) {
    lastStatePublish = hienTai;
    if (statusDirty) publishCurtainStatus();
    publishSafetyStatus();
  }
}
