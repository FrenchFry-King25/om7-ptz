#include "gimbal_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <freertos/stream_buffer.h>

#include "duml.h"

namespace gimbal {
namespace {

constexpr uint32_t kTxPeriodMs = 30;
constexpr uint32_t kHostTimeoutMs = 300;
constexpr uint32_t kTelPeriodMs = 1000;
constexpr uint8_t kSpeedTime = 10;  // 1.0 s per speed command
constexpr uint8_t kStopRepeats = 3;
constexpr uint16_t kMtu = 185;
constexpr size_t kMaxDevices = 32;
constexpr size_t kCandidateReserve = 4;  // busy rooms must not crowd out the gimbal
constexpr size_t kMaxSeenTypes = 64;

enum class State : uint8_t { Idle, Scanning, Connecting, Ready };

const char* stateName(State s) {
  switch (s) {
    case State::Idle: return "idle";
    case State::Scanning: return "scanning";
    case State::Connecting: return "connecting";
    case State::Ready: return "ready";
  }
  return "?";
}

struct Device {
  NimBLEAddress addr;
  int rssi;
  bool candidate;
  char name[32];
};

// Written by the NimBLE host task, read by loop(). g_devCount is published last.
Device g_devs[kMaxDevices];
volatile size_t g_devCount = 0;
volatile bool g_scanEnded = false;
size_t g_devPrinted = 0;

volatile bool g_disconnected = false;
volatile int g_discReason = 0;

State g_state = State::Idle;
NimBLEClient* g_client = nullptr;
NimBLERemoteCharacteristic* g_notifyChr = nullptr;
NimBLERemoteCharacteristic* g_writeChr = nullptr;
char g_peerName[32] = "";
int g_pendingConnect = -1;

StreamBufferHandle_t g_rx = nullptr;

uint8_t g_encoder = om::kCmdSpeed;
uint16_t g_seq = 1;
int16_t g_spYaw = 0, g_spPitch = 0, g_spRoll = 0;
bool g_moving = false;
uint8_t g_stopLeft = 0;
uint32_t g_lastHostMs = 0;
uint32_t g_lastTxMs = 0;
uint32_t g_txFrames = 0;
uint32_t g_txFails = 0;

// Pan sweep: yaw speed = peak * sin(phase), so position is a sine around the
// start point. The first half-cycle runs at half amplitude to center it.
bool g_sweep = false;
float g_sweepAmp = 0;   // 0.1 deg (half-width)
float g_sweepPeak = 0;  // 0.1 deg/s
float g_sweepPhase = 0;
bool g_sweepFirstHalf = false;
uint32_t g_sweepLastMs = 0;

uint32_t g_rxFrames = 0;
int g_battery = -1;
int g_charging = -1;
bool g_haveAtt = false;
int16_t g_attPitch = 0, g_attRoll = 0, g_attYaw = 0;
uint32_t g_lastTelMs = 0;
uint16_t g_seenTypes[kMaxSeenTypes];
size_t g_seenCount = 0;

bool hasCi(const char* hay, const char* needle) {
  const size_t n = strlen(needle);
  for (const char* p = hay; *p; ++p) {
    if (strncasecmp(p, needle, n) == 0) return true;
  }
  return false;
}

bool isCandidate(const char* name, const NimBLEAdvertisedDevice* d) {
  return strstr(name, "OM") != nullptr || hasCi(name, "osmo") ||
         d->isAdvertisingService(NimBLEUUID("fff0"));
}

class ScanCallbacks : public NimBLEScanCallbacks {
  void onResult(const NimBLEAdvertisedDevice* d) override {
    const size_t n = g_devCount;
    if (n >= kMaxDevices) return;
    for (size_t i = 0; i < n; ++i) {
      if (g_devs[i].addr == d->getAddress()) return;
    }
    const std::string name = d->getName();
    const bool candidate = isCandidate(name.c_str(), d);
    if (!candidate && n >= kMaxDevices - kCandidateReserve) return;
    Device& dev = g_devs[n];
    dev.addr = d->getAddress();
    dev.rssi = d->getRSSI();
    strlcpy(dev.name, name.c_str(), sizeof(dev.name));
    dev.candidate = candidate;
    g_devCount = n + 1;
  }

  void onScanEnd(const NimBLEScanResults&, int) override { g_scanEnded = true; }
} g_scanCb;

class ClientCallbacks : public NimBLEClientCallbacks {
  void onDisconnect(NimBLEClient*, int reason) override {
    g_discReason = reason;
    g_disconnected = true;
  }
} g_clientCb;

void onNotify(NimBLERemoteCharacteristic*, uint8_t* data, size_t len, bool) {
  if (g_rx) xStreamBufferSend(g_rx, data, len, 0);
}

void setState(State s) {
  g_state = s;
  reportState();
}

void printHex(const uint8_t* p, size_t n) {
  for (size_t i = 0; i < n; ++i) Serial.printf("%02x", p[i]);
}

void onFrame(const duml::Frame& f, void*) {
  ++g_rxFrames;

  const uint16_t type = (f.cmdSet << 8) | f.cmdId;
  bool seen = false;
  for (size_t i = 0; i < g_seenCount; ++i) seen |= g_seenTypes[i] == type;
  if (!seen && g_seenCount < kMaxSeenTypes) {
    g_seenTypes[g_seenCount++] = type;
    Serial.printf("# LOG rx-new src=%02x dst=%02x type=%02x set=%02x id=%02x len=%u data=",
                  f.sender, f.receiver, f.cmdType, f.cmdSet, f.cmdId,
                  static_cast<unsigned>(f.payloadLen));
    printHex(f.payload, f.payloadLen > 24 ? 24 : f.payloadLen);
    Serial.println();
  }

  if (f.cmdSet == 0x05 && f.cmdId == 0x06 && f.payloadLen >= 1) {
    g_battery = f.payload[0];
    g_charging = f.payload[f.payloadLen - 1] == 1;
  } else if (f.cmdSet == om::kCmdSetGimbal && f.cmdId == 0x05 && f.payloadLen >= 6) {
    g_attPitch = static_cast<int16_t>(f.payload[0] | (f.payload[1] << 8));
    g_attRoll = static_cast<int16_t>(f.payload[2] | (f.payload[3] << 8));
    g_attYaw = static_cast<int16_t>(f.payload[4] | (f.payload[5] << 8));
    g_haveAtt = true;
  }
}

duml::Parser g_parser(onFrame, nullptr);

void stopSweep(const char* why) {
  if (!g_sweep) return;
  g_sweep = false;
  g_stopLeft = kStopRepeats;
  Serial.printf("# SWEEP off %s\n", why);
}

void clearLink() {
  stopSweep("link");
  g_notifyChr = nullptr;
  g_writeChr = nullptr;
  g_moving = false;
  g_stopLeft = 0;
  g_spYaw = g_spPitch = g_spRoll = 0;
  g_parser.reset();
  if (g_rx) xStreamBufferReset(g_rx);
}

bool writeFrame(const uint8_t* buf, size_t len) {
  if (g_state != State::Ready || !g_writeChr || !len) return false;
  const uint16_t mtu = g_client->getMTU();
  const size_t chunk = mtu > 3 ? mtu - 3 : 20;
  for (size_t off = 0; off < len; off += chunk) {
    const size_t n = (len - off) < chunk ? (len - off) : chunk;
    if (!g_writeChr->writeValue(buf + off, n, false)) {
      ++g_txFails;
      return false;
    }
  }
  ++g_txFrames;
  return true;
}

uint16_t speedToPwm(int16_t v) {
  constexpr int32_t kFullScale = 1800;  // 180 deg/s maps to the PWM end stop
  int32_t p = om::kPwmCenter + (static_cast<int32_t>(v) * (om::kPwmMax - om::kPwmCenter)) / kFullScale;
  if (p < om::kPwmMin) p = om::kPwmMin;
  if (p > om::kPwmMax) p = om::kPwmMax;
  return static_cast<uint16_t>(p);
}

void sendMotion(int16_t yaw, int16_t pitch, int16_t roll) {
  uint8_t buf[32];
  size_t n;
  if (g_encoder == om::kCmdPwm) {
    n = om::buildPwm(buf, sizeof(buf), g_seq++, speedToPwm(pitch), speedToPwm(roll), speedToPwm(yaw));
  } else {
    n = om::buildRotate(buf, sizeof(buf), g_seq++, om::kCmdSpeed, yaw, roll, pitch,
                        om::kModeSpeed, kSpeedTime);
  }
  writeFrame(buf, n);
}

void doConnect(int index) {
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (scan->isScanning()) scan->stop();

  const size_t count = g_devCount;
  if (index == kAutoPick) {
    int best = -1;
    for (size_t i = 0; i < count; ++i) {
      if (g_devs[i].candidate && (best < 0 || g_devs[i].rssi > g_devs[best].rssi)) best = i;
    }
    index = best;
  }
  if (index < 0 || static_cast<size_t>(index) >= count) {
    Serial.println("# ERR no such device; scan first");
    setState(State::Idle);
    return;
  }

  const Device dev = g_devs[index];
  strlcpy(g_peerName, dev.name[0] ? dev.name : "?", sizeof(g_peerName));
  setState(State::Connecting);

  if (!g_client) {
    g_client = NimBLEDevice::createClient();
    g_client->setClientCallbacks(&g_clientCb, false);
    g_client->setConnectionParams(12, 24, 0, 400);  // 15-30 ms interval, 4 s supervision
    g_client->setConnectTimeout(5000);
  }

  g_disconnected = false;
  if (!g_client->connect(dev.addr)) {
    Serial.printf("# ERR connect to %s failed\n", dev.addr.toString().c_str());
    setState(State::Idle);
    return;
  }

  NimBLERemoteService* svc = g_client->getService(NimBLEUUID("fff0"));
  if (!svc) {
    Serial.println("# ERR service fff0 not found");
    g_client->disconnect();
    return;
  }
  g_notifyChr = svc->getCharacteristic(NimBLEUUID("fff4"));
  g_writeChr = svc->getCharacteristic(NimBLEUUID("fff5"));
  if (!g_notifyChr || !g_writeChr) {
    Serial.printf("# ERR missing characteristic fff4=%d fff5=%d\n", g_notifyChr != nullptr,
                  g_writeChr != nullptr);
    clearLink();
    g_client->disconnect();
    return;
  }

  bool subscribed = false;
  if (g_notifyChr->canNotify()) {
    subscribed = g_notifyChr->subscribe(true, onNotify);
  } else if (g_notifyChr->canIndicate()) {
    subscribed = g_notifyChr->subscribe(false, onNotify);
  }
  if (!subscribed) Serial.println("# ERR fff4 subscribe failed");

  if (g_notifyChr->canWrite()) {
    const uint8_t hello[2] = {0x01, 0x00};
    if (!g_notifyChr->writeValue(hello, sizeof(hello), true)) {
      Serial.println("# ERR fff4 01 00 write failed");
    }
  }

  Serial.printf("# LOG connected %s mtu=%u fff5 wnr=%d w=%d\n", dev.addr.toString().c_str(),
                g_client->getMTU(), g_writeChr->canWriteNoResponse(), g_writeChr->canWrite());
  setState(State::Ready);
}

void printScanResults() {
  const size_t n = g_devCount;
  while (g_devPrinted < n) {
    const Device& d = g_devs[g_devPrinted];
    Serial.printf("# SCAN %u %s %d %c %s\n", static_cast<unsigned>(g_devPrinted),
                  d.addr.toString().c_str(), d.rssi, d.candidate ? '*' : '-',
                  d.name[0] ? d.name : "(no name)");
    ++g_devPrinted;
  }
}

void telemetryTick(uint32_t now) {
  if (g_state != State::Ready || now - g_lastTelMs < kTelPeriodMs) return;
  g_lastTelMs = now;
  Serial.printf("# TEL bat=%d chg=%d rx=%lu tx=%lu txfail=%lu crcerr=%lu", g_battery, g_charging,
                static_cast<unsigned long>(g_rxFrames), static_cast<unsigned long>(g_txFrames),
                static_cast<unsigned long>(g_txFails),
                static_cast<unsigned long>(g_parser.crcErrors()));
  // Pocket 3 layout of 0x04/0x05; not yet confirmed for the OM series.
  if (g_haveAtt) Serial.printf(" att_raw=%d,%d,%d", g_attPitch, g_attRoll, g_attYaw);
  Serial.println();
}

void motionTick(uint32_t now) {
  if (g_state != State::Ready) return;

  if (g_moving && now - g_lastHostMs > kHostTimeoutMs) {
    Serial.println("# ERR host stopped sending speed; stopping");
    g_moving = false;
    g_spYaw = g_spPitch = g_spRoll = 0;
    g_stopLeft = kStopRepeats;
  }

  if (now - g_lastTxMs < kTxPeriodMs) return;
  if (g_sweep) {
    const float dt = (now - g_sweepLastMs) / 1000.0f;
    g_sweepLastMs = now;
    g_sweepPhase += (g_sweepPeak / g_sweepAmp) * dt;
    if (g_sweepFirstHalf && g_sweepPhase >= PI) g_sweepFirstHalf = false;
    if (g_sweepPhase >= TWO_PI) g_sweepPhase -= TWO_PI;
    const float scale = g_sweepFirstHalf ? 0.5f : 1.0f;
    sendMotion(static_cast<int16_t>(lroundf(g_sweepPeak * scale * sinf(g_sweepPhase))), 0, 0);
    g_lastTxMs = now;
  } else if (g_moving) {
    sendMotion(g_spYaw, g_spPitch, g_spRoll);
    g_lastTxMs = now;
  } else if (g_stopLeft) {
    sendMotion(0, 0, 0);
    --g_stopLeft;
    g_lastTxMs = now;
  }
}

}  // namespace

void begin() {
  g_rx = xStreamBufferCreate(2048, 1);
  NimBLEDevice::init("");
  NimBLEDevice::setMTU(kMtu);
  NimBLEDevice::setPower(9);

  NimBLEScan* scan = NimBLEDevice::getScan();
  scan->setScanCallbacks(&g_scanCb, false);
  scan->setActiveScan(true);
  scan->setInterval(160);  // 100 ms
  scan->setWindow(80);     // 50 ms
  scan->setDuplicateFilter(false);
}

void tick() {
  const uint32_t now = millis();

  if (g_disconnected) {
    g_disconnected = false;
    clearLink();
    Serial.printf("# LOG disconnected reason=%d\n", g_discReason);
    if (g_state != State::Scanning) setState(State::Idle);
  }

  if (g_state == State::Scanning) {
    printScanResults();
    if (g_scanEnded) {
      g_scanEnded = false;
      Serial.printf("# SCAN DONE %u\n", static_cast<unsigned>(g_devCount));
      setState(State::Idle);
    }
  }

  if (g_pendingConnect >= 0) {
    const int idx = g_pendingConnect;
    g_pendingConnect = -1;
    if (g_state == State::Scanning) printScanResults();
    doConnect(idx);
  }

  if (g_rx) {
    uint8_t tmp[128];
    size_t n;
    while ((n = xStreamBufferReceive(g_rx, tmp, sizeof(tmp), 0)) > 0) g_parser.feed(tmp, n);
  }

  motionTick(now);
  telemetryTick(now);
}

void startScan(uint8_t seconds) {
  if (g_state == State::Ready || g_state == State::Connecting) {
    Serial.println("# ERR disconnect before scanning");
    return;
  }
  NimBLEScan* scan = NimBLEDevice::getScan();
  if (scan->isScanning()) scan->stop();
  g_devCount = 0;
  g_devPrinted = 0;
  g_scanEnded = false;
  if (!seconds) seconds = 5;
  if (!scan->start(static_cast<uint32_t>(seconds) * 1000, false, true)) {
    Serial.println("# ERR scan start failed");
    return;
  }
  setState(State::Scanning);
}

void connect(uint8_t index) {
  if (g_state == State::Ready || g_state == State::Connecting) {
    Serial.println("# ERR already connected");
    return;
  }
  g_pendingConnect = index;
}

void disconnect() {
  if (g_client && g_client->isConnected()) {
    if (g_state == State::Ready) sendMotion(0, 0, 0);
    g_client->disconnect();
  } else {
    clearLink();
    setState(State::Idle);
  }
}

void setSpeed(int16_t yaw, int16_t pitch, int16_t roll) {
  const bool moving = yaw || pitch || roll;
  if (g_sweep) {
    if (!moving) return;
    stopSweep("manual");
    g_stopLeft = 0;
  }
  g_lastHostMs = millis();
  g_spYaw = yaw;
  g_spPitch = pitch;
  g_spRoll = roll;
  if (g_moving && !moving) g_stopLeft = kStopRepeats;
  g_moving = moving;
}

void moveAngle(int16_t yaw, int16_t pitch, int16_t roll, uint8_t duration, bool relative) {
  if (g_state != State::Ready) {
    Serial.println("# ERR not connected");
    return;
  }
  stopSweep("angle");
  // A trailing zero-speed frame would cancel the angle move.
  g_moving = false;
  g_stopLeft = 0;
  g_spYaw = g_spPitch = g_spRoll = 0;

  uint8_t buf[32];
  const size_t n = om::buildRotate(buf, sizeof(buf), g_seq++, om::kCmdAngle, yaw, roll, pitch,
                                   relative ? om::kModeRelative : om::kModeAbsolute, duration);
  writeFrame(buf, n);
  g_lastTxMs = millis();
}

void recenter() { moveAngle(0, 0, 0, 10, false); }

void setSweep(uint16_t halfWidth, uint16_t peakSpeed) {
  if (!halfWidth || !peakSpeed) {
    stopSweep("host");
    return;
  }
  if (g_state != State::Ready) {
    Serial.println("# ERR not connected");
    return;
  }
  g_sweepAmp = constrain(halfWidth, 50, 1700);
  g_sweepPeak = constrain(peakSpeed, 50, 1200);
  if (!g_sweep) {
    g_moving = false;
    g_stopLeft = 0;
    g_spYaw = g_spPitch = g_spRoll = 0;
    g_sweepPhase = 0;
    g_sweepFirstHalf = true;
    g_sweepLastMs = millis();
    g_sweep = true;
  }
  Serial.printf("# SWEEP on width=%d speed=%d\n", static_cast<int>(g_sweepAmp),
                static_cast<int>(g_sweepPeak));
}

bool setEncoder(uint8_t cmdId) {
  if (cmdId != om::kCmdSpeed && cmdId != om::kCmdPwm) return false;
  g_encoder = cmdId;
  reportState();
  return true;
}

void reportState() {
  Serial.printf("# STATE %s enc=%02x", stateName(g_state), g_encoder);
  if (g_state == State::Ready || g_state == State::Connecting) Serial.printf(" peer=%s", g_peerName);
  if (g_state == State::Ready && g_client) Serial.printf(" mtu=%u", g_client->getMTU());
  Serial.println();
}

}  // namespace gimbal
