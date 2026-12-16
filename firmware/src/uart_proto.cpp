#include "uart_proto.h"

#include <Arduino.h>

#include "gimbal_link.h"
#include "zoom.h"

namespace uart {
namespace {

constexpr uint32_t kByteTimeoutMs = 100;

enum class Rx : uint8_t { Sync, Cmd, Len, Payload, Check };

Rx g_rx = Rx::Sync;
uint8_t g_cmd = 0;
uint8_t g_len = 0;
uint8_t g_pos = 0;
uint8_t g_xor = 0;
uint8_t g_buf[32];
uint32_t g_lastByteMs = 0;

NullZoom g_zoom;
ZoomOutput* g_zoomOut = &g_zoom;

int16_t i16(const uint8_t* p) { return static_cast<int16_t>(p[0] | (p[1] << 8)); }

void dispatch(uint8_t cmd, const uint8_t* p, uint8_t n) {
  switch (cmd) {
    case kPing:
      gimbal::reportState();
      break;
    case kScan:
      gimbal::startScan(n >= 1 ? p[0] : 5);
      break;
    case kConnect:
      gimbal::connect(n >= 1 ? p[0] : gimbal::kAutoPick);
      break;
    case kDisconnect:
      gimbal::disconnect();
      break;
    case kSpeed:
      if (n < 6) break;
      gimbal::setSpeed(i16(p), i16(p + 2), i16(p + 4));
      return;
    case kAngle:
      if (n < 7) break;
      gimbal::moveAngle(i16(p), i16(p + 2), i16(p + 4), p[6], n >= 8 && p[7]);
      return;
    case kRecenter:
      gimbal::recenter();
      return;
    case kEncoder:
      if (n < 1 || !gimbal::setEncoder(p[0])) break;
      return;
    case kSweep:
      if (n < 4) break;
      gimbal::setSweep(p[0] | (p[1] << 8), p[2] | (p[3] << 8));
      return;
    case kZoom:
      if (n < 1) break;
      g_zoomOut->setZoomSpeed(static_cast<int8_t>(p[0]));
      Serial.printf("# LOG zoom %d (backend: %s)\n", static_cast<int8_t>(p[0]), g_zoomOut->name());
      return;
    default:
      Serial.printf("# ERR unknown cmd %02x\n", cmd);
      return;
  }
  if (cmd >= kSpeed) Serial.printf("# ERR bad payload for cmd %02x len=%u\n", cmd, n);
}

}  // namespace

void poll() {
  const uint32_t now = millis();
  if (g_rx != Rx::Sync && now - g_lastByteMs > kByteTimeoutMs) g_rx = Rx::Sync;

  while (Serial.available()) {
    const uint8_t b = Serial.read();
    g_lastByteMs = now;
    switch (g_rx) {
      case Rx::Sync:
        if (b == kSync) g_rx = Rx::Cmd;
        break;
      case Rx::Cmd:
        g_cmd = b;
        g_xor = b;
        g_rx = Rx::Len;
        break;
      case Rx::Len:
        if (b > sizeof(g_buf)) {
          g_rx = Rx::Sync;
          break;
        }
        g_len = b;
        g_xor ^= b;
        g_pos = 0;
        g_rx = g_len ? Rx::Payload : Rx::Check;
        break;
      case Rx::Payload:
        g_buf[g_pos++] = b;
        g_xor ^= b;
        if (g_pos == g_len) g_rx = Rx::Check;
        break;
      case Rx::Check:
        if (b == g_xor) {
          dispatch(g_cmd, g_buf, g_len);
        } else {
          Serial.printf("# ERR uart checksum cmd=%02x\n", g_cmd);
        }
        g_rx = Rx::Sync;
        break;
    }
  }
}

}  // namespace uart
