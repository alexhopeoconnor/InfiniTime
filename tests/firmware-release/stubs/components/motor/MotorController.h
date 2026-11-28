#pragma once

#include <cstdint>

namespace Pinetime::Controllers {
  class MotorController {
  public:
    void Init() {
    }

    void RunForDuration(uint8_t) {
    }

    void StartRinging() {
      ringing = true;
      ++startRingingCount;
    }

    void StopRinging() {
      ringing = false;
      ++stopRingingCount;
    }

    bool IsRinging() const {
      return ringing;
    }

    bool ringing = false;
    unsigned startRingingCount = 0;
    unsigned stopRingingCount = 0;
  };
}
