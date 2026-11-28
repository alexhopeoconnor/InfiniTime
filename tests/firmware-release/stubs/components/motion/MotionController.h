#pragma once

#include <cstdint>

namespace Pinetime::Controllers {
  class MotionService;

  class MotionController {
  public:
    void SetService(MotionService* newService) {
      service = newService;
    }

    uint32_t NbSteps() const {
      return steps;
    }

    int16_t X() const {
      return x;
    }

    int16_t Y() const {
      return y;
    }

    int16_t Z() const {
      return z;
    }

    MotionService* service = nullptr;
    uint32_t steps = 0;
    int16_t x = 0;
    int16_t y = 0;
    int16_t z = 0;
  };
}
