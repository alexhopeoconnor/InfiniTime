#pragma once

namespace Pinetime::Controllers {
  class AlarmController {
  public:
    bool IsAlerting() const {
      return alerting;
    }

    bool alerting = false;
  };
}
