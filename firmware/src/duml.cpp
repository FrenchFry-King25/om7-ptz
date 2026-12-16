#include "duml.h"

#include <string.h>

namespace duml {

uint8_t crc8(const uint8_t* data, size_t len, uint8_t seed) {
  uint8_t c = seed;
  for (size_t i = 0; i < len; ++i) {
    c ^= data[i];
    for (int b = 0; b < 8; ++b) c = (c & 1) ? (c >> 1) ^ 0x8C : (c >> 1);
  }
  return c;
}

uint16_t crc16(const uint8_t* data, size_t len, uint16_t seed) {
  uint16_t c = seed;
  for (size_t i = 0; i < len; ++i) {
    c ^= data[i];
    for (int b = 0; b < 8; ++b) c = (c & 1) ? (c >> 1) ^ 0x8408 : (c >> 1);
  }
  return c;
}

size_t encode(const Frame& f, uint8_t* out, size_t cap) {
  const size_t total = kOverhead + f.payloadLen;
  if (total > kMaxFrame || total > cap) return 0;

  out[0] = kSof;
  out[1] = total & 0xFF;
  out[2] = ((total >> 8) & 0x03) | (kVersion << 2);
  out[3] = crc8(out, 3);
  out[4] = f.sender;
  out[5] = f.receiver;
  out[6] = f.seq & 0xFF;
  out[7] = f.seq >> 8;
  out[8] = f.cmdType;
  out[9] = f.cmdSet;
  out[10] = f.cmdId;
  if (f.payloadLen) memcpy(out + 11, f.payload, f.payloadLen);
  const uint16_t c = crc16(out, total - 2);
  out[total - 2] = c & 0xFF;
  out[total - 1] = c >> 8;
  return total;
}

void Parser::feed(const uint8_t* data, size_t len) {
  while (len) {
    size_t n = sizeof(buf_) - len_;
    if (n > len) n = len;
    memcpy(buf_ + len_, data, n);
    len_ += n;
    data += n;
    len -= n;
    drain();
    if (len_ == sizeof(buf_)) len_ = 0;  // unparseable garbage filled the buffer
  }
}

void Parser::drain() {
  size_t start = 0;
  auto drop = [&](size_t k) { start += k; };

  while (len_ - start >= 4) {
    const uint8_t* p = buf_ + start;
    if (p[0] != kSof) {
      const void* hit = memchr(p, kSof, len_ - start);
      if (!hit) {
        start = len_;
        break;
      }
      drop(static_cast<const uint8_t*>(hit) - p);
      continue;
    }
    if (crc8(p, 3) != p[3]) {
      drop(1);
      continue;
    }
    const size_t total = p[1] | ((p[2] & 0x03) << 8);
    if (total < kOverhead || total > sizeof(buf_)) {
      drop(1);
      continue;
    }
    if (len_ - start < total) break;

    const uint16_t got = p[total - 2] | (p[total - 1] << 8);
    if (crc16(p, total - 2) != got) {
      ++crcErrors_;
      drop(1);
      continue;
    }

    Frame f;
    f.sender = p[4];
    f.receiver = p[5];
    f.seq = p[6] | (p[7] << 8);
    f.cmdType = p[8];
    f.cmdSet = p[9];
    f.cmdId = p[10];
    f.payload = p + 11;
    f.payloadLen = total - kOverhead;
    if (handler_) handler_(f, ctx_);
    drop(total);
  }

  if (start) {
    memmove(buf_, buf_ + start, len_ - start);
    len_ -= start;
  }
}

}  // namespace duml

namespace om {

static void putI16(uint8_t* p, int16_t v) {
  p[0] = static_cast<uint16_t>(v) & 0xFF;
  p[1] = static_cast<uint16_t>(v) >> 8;
}

static void putU16(uint8_t* p, uint16_t v) {
  p[0] = v & 0xFF;
  p[1] = v >> 8;
}

size_t buildRotate(uint8_t* out, size_t cap, uint16_t seq, uint8_t cmdId,
                   int16_t yaw, int16_t roll, int16_t pitch, uint8_t mode, uint8_t time) {
  uint8_t payload[8];
  putI16(payload + 0, yaw);
  putI16(payload + 2, roll);
  putI16(payload + 4, pitch);
  payload[6] = mode;
  payload[7] = time;
  const duml::Frame f{duml::kDevApp, duml::kDevGimbal, seq, 0x00,
                      kCmdSetGimbal, cmdId, payload, sizeof(payload)};
  return duml::encode(f, out, cap);
}

size_t buildPwm(uint8_t* out, size_t cap, uint16_t seq,
                uint16_t pitch, uint16_t roll, uint16_t yaw) {
  uint8_t payload[6];
  putU16(payload + 0, pitch);
  putU16(payload + 2, roll);
  putU16(payload + 4, yaw);
  const duml::Frame f{duml::kDevApp, duml::kDevGimbal, seq, 0x00,
                      kCmdSetGimbal, kCmdPwm, payload, sizeof(payload)};
  return duml::encode(f, out, cap);
}

}  // namespace om
