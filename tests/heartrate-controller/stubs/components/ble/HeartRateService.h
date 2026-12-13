#pragma once

#include <cstdint>

namespace Pinetime::Controllers {
  class HeartRateService {
  public:
    unsigned notifications = 0;

    uint8_t lastBpm = 0;

    void OnNewHeartRateValue(uint8_t bpm) {
      lastBpm = bpm;
      ++notifications;
    }
  };
}
