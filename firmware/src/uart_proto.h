#pragma once

#include <stdint.h>

// Host -> ESP32 frames: A5 | cmd | len | payload[len] | xor(cmd, len, payload...)
// ESP32 -> host: newline-terminated text lines starting with "# ".
//
// Multi-byte values are little-endian. Angles/speeds are in 0.1 deg or 0.1 deg/s,
// ordered yaw (pan), pitch (tilt), roll.
namespace uart {

constexpr uint8_t kSync = 0xA5;

enum Cmd : uint8_t {
  kPing = 0x00,        // -> # STATE
  kScan = 0x01,        // [seconds u8]?           default 5
  kConnect = 0x02,     // [index u8]?             0xFF / omitted = best candidate
  kDisconnect = 0x03,
  kSpeed = 0x10,       // yaw i16, pitch i16, roll i16
  kAngle = 0x11,       // yaw i16, pitch i16, roll i16, duration u8 (0.1 s), [relative u8]?
  kRecenter = 0x12,
  kEncoder = 0x13,     // 0x0C speed control, 0x01 PWM control
  kSweep = 0x14,       // half-width u16 (0.1 deg), peak speed u16 (0.1 deg/s); 0 = off
  kZoom = 0x20,        // speed i8 (accepted, not wired to anything yet)
};

void poll();

}  // namespace uart
