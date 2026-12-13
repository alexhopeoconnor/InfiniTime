#pragma once

#include <algorithm>
#include <array>
#include <cstdint>

#include <FreeRTOS.h>
#include <components/heartrate/HeartRateSample.h>

namespace Pinetime::Applications {
  // Collects up to three consecutive fresh analyses.  Scheduled acquisitions
  // finish on the first complete window; in Live every subsequent fresh
  // analysis after the first three is represented by the latest three values.
  class HeartRateWindow {
  public:
    static constexpr uint8_t capacity = 3;
    static constexpr TickType_t maxSpanTicks = 2 * configTICK_RATE_HZ;

    void Reset() {
      count = 0;
      values.fill(0);
      ticks.fill(0);
    }

    // In Live, slide a completed window before checking the new three-value span.
    bool Add(TickType_t tick, uint8_t bpm) {
      if (count == capacity) {
        for (uint8_t i = 1; i < capacity; ++i) {
          values[i - 1] = values[i];
          ticks[i - 1] = ticks[i];
        }
        --count;
      }
      if (count > 0 && tick - ticks[0] > maxSpanTicks) {
        count = 0;
      }
      values[count] = bpm;
      ticks[count++] = tick;
      return count == capacity;
    }

    uint8_t Count() const {
      return count;
    }

    Controllers::HeartRateSample Sample() const {
      if (count != capacity) {
        return {};
      }
      auto sorted = values;
      std::sort(sorted.begin(), sorted.end());
      return {ticks.back(),
              static_cast<uint16_t>(ticks.back() - ticks.front()),
              values.back(),
              sorted[1],
              sorted.front(),
              sorted.back(),
              capacity};
    }

  private:
    std::array<uint8_t, capacity> values {};
    std::array<TickType_t, capacity> ticks {};
    uint8_t count = 0;
  };
}
