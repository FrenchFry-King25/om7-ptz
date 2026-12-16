#pragma once

#include <stdint.h>

namespace gimbal {

constexpr uint8_t kAutoPick = 0xFF;

void begin();
void tick();  // call from loop()

void startScan(uint8_t seconds);
void connect(uint8_t index);  // index from the last scan list, or kAutoPick
void disconnect();

// Velocities in 0.1 deg/s. Re-sent every 30 ms while non-zero; must be refreshed
// by the host at least every 300 ms or motion stops.
void setSpeed(int16_t yaw, int16_t pitch, int16_t roll);

// Angles in 0.1 deg, duration in 0.1 s.
void moveAngle(int16_t yaw, int16_t pitch, int16_t roll, uint8_t duration, bool relative);
void recenter();

// Continuous pan back and forth around the current heading. Half-width in
// 0.1 deg, peak speed in 0.1 deg/s; either 0 stops. Manual motion, angle moves
// and disconnects also stop it.
void setSweep(uint16_t halfWidth, uint16_t peakSpeed);

// 0x0C = speed control, 0x01 = PWM-style control.
bool setEncoder(uint8_t cmdId);

void reportState();

}  // namespace gimbal
