// Exercises the production notification preview transitions: a tap converts
// the preview into the normal list, and a preview still expires on its timer.
#include <cassert>
#include <iostream>

#include "components/ble/AlertNotificationService.h"
#include "components/ble/NotificationManager.h"
#include "displayapp/DisplayApp.h"
#include "displayapp/screens/Notifications.h"

using Pinetime::Applications::DisplayApp;
using Pinetime::Applications::TouchEvents;
using Pinetime::Applications::Screens::Notifications;
using Pinetime::Controllers::AlertNotificationService;
using Pinetime::Controllers::MotorController;
using Pinetime::Controllers::NotificationManager;
using Pinetime::System::SystemTask;

namespace {
  TickType_t now = 0;
}

TickType_t xTaskGetTickCount() {
  return now;
}

void vTaskDelay(TickType_t delay) {
  now += delay;
}

void Pinetime::Applications::Screens::Screen::RefreshTaskCallback(lv_task_t* task) {
  static_cast<Notifications*>(task->user_data)->Refresh();
}

void DisplayApp::SetFullRefresh(DisplayApp::FullRefreshDirections) {
}

int main() {
  // A tap releases the preview wake lock and makes the screen behave like the
  // normal notification list, rather than staying stuck in preview mode.
  {
    SystemTask systemTask;
    NotificationManager notificationManager;
    AlertNotificationService alertService;
    MotorController motorController;
    now = 0;
    {
      Notifications notifications {nullptr, notificationManager, alertService, motorController, systemTask, Notifications::Modes::Preview};
      assert(systemTask.WakeLocksHeld() == 1);
      assert(!notifications.OnTouchEvent(TouchEvents::Tap));
      assert(systemTask.WakeLocksHeld() == 0);
      assert(motorController.stopRingingCount >= 1);

      // Swipe-down now runs the normal-list path and consumes the gesture.
      assert(notifications.OnTouchEvent(TouchEvents::SwipeDown));
    }
    assert(systemTask.WakeLocksHeld() == 0);
  }

  // An unrelated gesture remains unconsumed in preview mode and keeps the lock.
  {
    SystemTask systemTask;
    NotificationManager notificationManager;
    AlertNotificationService alertService;
    MotorController motorController;
    now = 0;
    {
      Notifications notifications {nullptr, notificationManager, alertService, motorController, systemTask, Notifications::Modes::Preview};
      assert(!notifications.OnTouchEvent(TouchEvents::SwipeLeft));
      assert(systemTask.WakeLocksHeld() == 1);
    }
    assert(systemTask.WakeLocksHeld() == 0);
  }

  // Direct interaction is idempotent and also switches to normal mode.
  {
    SystemTask systemTask;
    NotificationManager notificationManager;
    AlertNotificationService alertService;
    MotorController motorController;
    now = 0;
    {
      Notifications notifications {nullptr, notificationManager, alertService, motorController, systemTask, Notifications::Modes::Preview};
      notifications.OnPreviewInteraction();
      assert(systemTask.WakeLocksHeld() == 0);
      notifications.OnPreviewInteraction();
      assert(systemTask.WakeLocksHeld() == 0);
      assert(notifications.OnTouchEvent(TouchEvents::SwipeDown));
    }
  }

  // The seven-second preview timer still dismisses the screen, and leaving it
  // releases the wake lock through the destructor.
  {
    SystemTask systemTask;
    NotificationManager notificationManager;
    AlertNotificationService alertService;
    MotorController motorController;
    now = 0;
    {
      Notifications notifications {nullptr, notificationManager, alertService, motorController, systemTask, Notifications::Modes::Preview};
      assert(notifications.IsRunning());
      now = pdMS_TO_TICKS(8000);
      notifications.Refresh();
      assert(!notifications.IsRunning());
      assert(systemTask.WakeLocksHeld() == 1);
    }
    assert(systemTask.WakeLocksHeld() == 0);
  }

  std::cout << "Notification preview tap, gesture, interaction and timeout regressions passed\n";
}
