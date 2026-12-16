#include <Arduino.h>
#include <string.h>

#include "duml.h"
#include "gimbal_link.h"
#include "uart_proto.h"

namespace {

// Speed command, seq 1, yaw -150 deg/s: byte-identical to alkersan/om-research's
// OM rotate packet. Kept in sync with tools/duml_selftest.py.
const uint8_t kSelfTestFrame[] = {0x55, 0x15, 0x04, 0xa9, 0x02, 0x04, 0x01, 0x00, 0x00, 0x04, 0x0c,
                                  0x24, 0xfa, 0x00, 0x00, 0x00, 0x00, 0x80, 0x0a, 0x04, 0x9e};

void selfTest() {
  uint8_t buf[32];
  const size_t n = om::buildRotate(buf, sizeof(buf), 1, om::kCmdSpeed, -1500, 0, 0, om::kModeSpeed, 10);
  const bool ok = n == sizeof(kSelfTestFrame) && memcmp(buf, kSelfTestFrame, n) == 0;
  Serial.printf("# LOG duml selftest %s\n", ok ? "pass" : "FAIL");
}

}  // namespace

void ledsOff() {
#if CONFIG_IDF_TARGET_ESP32S3
  // S3 DevKitC-style boards put a WS2812 on GPIO48 (v1.0) or GPIO38 (v1.1).
  rgbLedWrite(48, 0, 0, 0);
  rgbLedWrite(38, 0, 0, 0);
#endif
}

void setup() {
  ledsOff();
  Serial.setRxBufferSize(1024);
  Serial.begin(115200);
  delay(100);
  Serial.println();
  Serial.println("# LOG om7-bridge boot");
  selfTest();
  gimbal::begin();
  gimbal::reportState();
}

void loop() {
  uart::poll();
  gimbal::tick();
  delay(1);
}
