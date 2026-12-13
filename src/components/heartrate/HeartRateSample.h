#pragma once

#include <cstdint>
#include <FreeRTOS.h>

namespace Pinetime::Controllers {
  struct HeartRateSample {
    TickType_t tick;
    uint16_t spanTicks;
    uint8_t latest, median, minimum, maximum, count;
  };
}
