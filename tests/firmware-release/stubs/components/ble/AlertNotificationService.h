#pragma once

namespace Pinetime::Controllers {
  class AlertNotificationService {
  public:
    void AcceptIncomingCall() {
      ++acceptCalls;
    }

    void RejectIncomingCall() {
      ++rejectCalls;
    }

    void MuteIncomingCall() {
      ++muteCalls;
    }

    unsigned acceptCalls = 0;
    unsigned rejectCalls = 0;
    unsigned muteCalls = 0;
  };
}
