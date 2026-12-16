#pragma once

#include <stdint.h>

// Zoom lives on the iPhone, not the gimbal. A future backend (BLE HID consumer
// volume keys, or a Wi-Fi camera app API) implements this without touching the
// gimbal link.
class ZoomOutput {
 public:
  virtual ~ZoomOutput() = default;

  // -127 = zoom out full speed, 0 = stop, 127 = zoom in full speed.
  virtual void setZoomSpeed(int8_t speed) = 0;
  virtual const char* name() const = 0;
};

class NullZoom : public ZoomOutput {
 public:
  void setZoomSpeed(int8_t) override {}
  const char* name() const override { return "none"; }
};
