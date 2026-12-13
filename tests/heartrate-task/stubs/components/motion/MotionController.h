#pragma once
#include <cstdint>

namespace Pinetime::Controllers {
  class MotionController {
  public:
    uint32_t NbSteps() const {
      return 0;
    }

    int16_t CurrentShakeSpeed() const {
      return 0;
    }
  };
}
