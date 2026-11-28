#pragma once

#include <cstdint>

namespace Pinetime::Controllers {
  class HeartRateService;

  class HeartRateController {
  public:
    void SetService(HeartRateService* newService) {
      service = newService;
    }

    uint8_t HeartRate() const {
      return heartRate;
    }

    HeartRateService* service = nullptr;
    uint8_t heartRate = 0;
  };
}
