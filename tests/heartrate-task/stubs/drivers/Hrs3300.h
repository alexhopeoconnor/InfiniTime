#pragma once
#include <cstdint>
#include <vector>
#include <task.h>

namespace Pinetime::Drivers {
  class Hrs3300 {
  public:
    struct Data { bool valid; uint16_t hrs; uint16_t als; };
    std::vector<TickType_t> reads;
    std::vector<unsigned> invalidReads;
    TickType_t readCost = 0;
    unsigned enables = 0;
    unsigned disables = 0;
    void Enable() { ++enables; }
    void Disable() { ++disables; }
    Data ReadHrsAls() {
      const unsigned index = reads.size();
      reads.push_back(xTaskGetTickCount());
      bool valid = true;
      for (const auto invalid : invalidReads) {
        if (invalid == index) {
          valid = false;
          break;
        }
      }
      vTaskDelay(readCost);
      return {valid, 4000, 0};
    }
  };
}
