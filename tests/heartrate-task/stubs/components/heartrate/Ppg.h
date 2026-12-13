#pragma once
#include <cstdint>
#include <vector>

namespace TestPpg {
  inline std::vector<int> results;
  inline std::vector<bool> freshFlags;
  inline unsigned index = 0;
  inline unsigned partialResets = 0;
  inline unsigned calls = 0;
  inline unsigned analysisInterval = 1;
  inline std::vector<int8_t> ambientResults;
  inline unsigned ambientIndex = 0;

  inline void ResetTrace() {
    results.clear();
    freshFlags.clear();
    index = 0;
    partialResets = 0;
    calls = 0;
    analysisInterval = 1;
    ambientResults.clear();
    ambientIndex = 0;
  }
}

namespace Pinetime::Controllers {
  class Ppg {
  public:
    static constexpr int deltaTms = 100;

    struct Result {
      int bpm;
      bool analyzed;
      bool freshPeak;
    };

    int8_t Preprocess(uint16_t, uint16_t) {
      if (TestPpg::ambientIndex >= TestPpg::ambientResults.size()) {
        return 0;
      }
      return TestPpg::ambientResults[TestPpg::ambientIndex++];
    }

    Result HeartRate() {
      const unsigned call = TestPpg::calls++;
      if (TestPpg::analysisInterval > 1 && call % TestPpg::analysisInterval != 0) {
        return {0, false, false};
      }
      if (TestPpg::index >= TestPpg::results.size()) {
        return {0, false, false};
      }
      const auto index = TestPpg::index++;
      const int bpm = TestPpg::results[index];
      const bool fresh = index < TestPpg::freshFlags.size() ? TestPpg::freshFlags[index] : bpm > 0;
      return {bpm, true, fresh};
    }

    void Reset(bool all) {
      if (!all) {
        ++TestPpg::partialResets;
      } else {
        TestPpg::calls = 0;
      }
    }
  };
}
