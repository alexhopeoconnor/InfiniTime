#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace Pinetime::Controllers {
  class NotificationManager {
  public:
    enum class Categories {
      Unknown,
      SimpleAlert,
      Email,
      News,
      IncomingCall,
      MissedCall,
      Sms,
      VoiceMail,
      Schedule,
      HighProriotyAlert,
      InstantMessage
    };

    struct Notification {
      using Id = uint8_t;
      using Idx = uint8_t;

      std::array<char, 101> message {};
      uint8_t size = 0;
      Categories category = Categories::Unknown;
      Id id = 0;
      bool valid = false;

      const char* Message() const {
        return message.data();
      }

      const char* Title() const {
        return message.data();
      }
    };

    void Push(Notification&& notification) {
      lastNotification = std::move(notification);
      lastNotification.valid = true;
      ++pushedCount;
    }

    Notification GetLastNotification() const {
      return lastNotification;
    }

    Notification Get(Notification::Id) const {
      return {};
    }

    Notification GetNext(Notification::Id) const {
      return {};
    }

    Notification GetPrevious(Notification::Id) const {
      return {};
    }

    Notification::Idx IndexOf(Notification::Id) const {
      return 0;
    }

    bool ClearNewNotificationFlag() {
      return false;
    }

    bool AreNewNotificationsAvailable() const {
      return false;
    }

    void Dismiss(Notification::Id) {
      ++dismissCalls;
    }

    size_t NbNotifications() const {
      return pushedCount;
    }

    const Notification& LastNotification() const {
      return lastNotification;
    }

    unsigned PushedCount() const {
      return pushedCount;
    }

    unsigned DismissCalls() const {
      return dismissCalls;
    }

  private:
    Notification lastNotification;
    unsigned pushedCount = 0;
    unsigned dismissCalls = 0;
  };
}
