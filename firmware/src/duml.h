#pragma once

#include <stddef.h>
#include <stdint.h>

// DJI DUML v1 framing:
//   [0x55][len_lo][ver<<2 | len_hi][crc8] [sender][receiver] [seq: u16 LE]
//   [cmd_type][cmd_set][cmd_id] [payload...] [crc16: u16 LE]
// len counts the whole frame (13 bytes overhead + payload).
namespace duml {

constexpr uint8_t kSof = 0x55;
constexpr uint8_t kVersion = 1;
constexpr size_t kOverhead = 13;
constexpr size_t kMaxFrame = 1023;

constexpr uint8_t kDevApp = 0x02;
constexpr uint8_t kDevGimbal = 0x04;

uint8_t crc8(const uint8_t* data, size_t len, uint8_t seed = 0x77);
uint16_t crc16(const uint8_t* data, size_t len, uint16_t seed = 0x3692);

struct Frame {
  uint8_t sender;
  uint8_t receiver;
  uint16_t seq;
  uint8_t cmdType;
  uint8_t cmdSet;
  uint8_t cmdId;
  const uint8_t* payload;
  size_t payloadLen;
};

// Returns the encoded length, or 0 if `cap` is too small.
size_t encode(const Frame& f, uint8_t* out, size_t cap);

// Byte-stream reassembler. Resyncs on 0x55 and drops anything failing CRC.
class Parser {
 public:
  using Handler = void (*)(const Frame& f, void* ctx);

  Parser(Handler handler, void* ctx) : handler_(handler), ctx_(ctx) {}
  void feed(const uint8_t* data, size_t len);
  void reset() { len_ = 0; }
  uint32_t crcErrors() const { return crcErrors_; }

 private:
  void drain();

  Handler handler_;
  void* ctx_;
  uint8_t buf_[512];
  size_t len_ = 0;
  uint32_t crcErrors_ = 0;
};

}  // namespace duml

// Osmo Mobile gimbal commands (cmd_set 0x04), as used by OM2-OM4 captures.
namespace om {

constexpr uint8_t kCmdSetGimbal = 0x04;
constexpr uint8_t kCmdPwm = 0x01;
constexpr uint8_t kCmdSpeed = 0x0C;
constexpr uint8_t kCmdAngle = 0x14;

constexpr uint8_t kModeRelative = 0x04;
constexpr uint8_t kModeAbsolute = 0x05;
constexpr uint8_t kModeSpeed = 0x80;

constexpr uint16_t kPwmMin = 363;
constexpr uint16_t kPwmCenter = 1024;
constexpr uint16_t kPwmMax = 1685;

// Payload: yaw, roll, pitch (int16 LE, 0.1 deg or 0.1 deg/s), mode, time (0.1 s).
size_t buildRotate(uint8_t* out, size_t cap, uint16_t seq, uint8_t cmdId,
                   int16_t yaw, int16_t roll, int16_t pitch, uint8_t mode, uint8_t time);

// Payload: pitch, roll, yaw (uint16 LE, 363..1685, 1024 = stationary).
size_t buildPwm(uint8_t* out, size_t cap, uint16_t seq,
                uint16_t pitch, uint16_t roll, uint16_t yaw);

}  // namespace om
