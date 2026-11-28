#pragma once

#include <cstdint>

#include <FreeRTOS.h>
#include <task.h>

#include "components/ble/NotificationManager.h"
#include "components/settings/Settings.h"
#include "displayapp/apps/Apps.h"
#include "displayapp/Controllers.h"
#include <systemtask/Messages.h>

namespace Pinetime::System {
  class SystemTask {
  public:
    void PushMessage(Messages message) {
      lastMessage = message;
      if (message == Messages::DisableSleeping) {
        ++wakeLocksHeld;
        ++disableSleepingMessages;
      } else if (message == Messages::EnableSleeping) {
        ++enableSleepingMessages;
        if (wakeLocksHeld > 0) {
          --wakeLocksHeld;
        }
      } else if (message == Messages::StartFileTransfer) {
        ++startFileTransferMessages;
        ++wakeLocksHeld;
      } else if (message == Messages::StopFileTransfer) {
        ++stopFileTransferMessages;
        if (wakeLocksHeld > 0) {
          --wakeLocksHeld;
        }
      }
    }

    bool IsSleeping() const {
      return false;
    }

    Controllers::Settings& GetSettings() {
      return settings;
    }

    Controllers::NotificationManager& GetNotificationManager() {
      return notificationManager;
    }

    unsigned WakeLocksHeld() const {
      return wakeLocksHeld;
    }

    unsigned EnableSleepingMessages() const {
      return enableSleepingMessages;
    }

    unsigned DisableSleepingMessages() const {
      return disableSleepingMessages;
    }

    unsigned StartFileTransferMessages() const {
      return startFileTransferMessages;
    }

    unsigned StopFileTransferMessages() const {
      return stopFileTransferMessages;
    }

    Messages LastMessage() const {
      return lastMessage;
    }

  private:
    Controllers::Settings settings;
    Controllers::NotificationManager notificationManager;
    Messages lastMessage = Messages::GoToSleep;
    unsigned wakeLocksHeld = 0;
    unsigned enableSleepingMessages = 0;
    unsigned disableSleepingMessages = 0;
    unsigned startFileTransferMessages = 0;
    unsigned stopFileTransferMessages = 0;
  };
}
