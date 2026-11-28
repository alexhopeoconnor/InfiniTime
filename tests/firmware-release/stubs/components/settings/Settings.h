#pragma once

#include <cstdint>

namespace Pinetime::Controllers {
  class Settings {
  public:
    enum class DfuAndFsMode : uint8_t { Disabled, Enabled };

    DfuAndFsMode GetDfuAndFsMode() const {
      return dfuAndFsMode;
    }

    void SetDfuAndFsMode(DfuAndFsMode mode) {
      dfuAndFsMode = mode;
    }

  private:
    DfuAndFsMode dfuAndFsMode = DfuAndFsMode::Enabled;
  };
}
