// Compiles the production timer screen and wake-lock implementation against
// minimal LVGL/RTOS fakes. The timer controller remains production code.
#include <cassert>
#include <chrono>
#include <iostream>

#include "components/timer/Timer.h"
#include "displayapp/screens/Timer.h"
#include "systemtask/SystemTask.h"

using Pinetime::Applications::Screens::Timer;
using Pinetime::Controllers::MotorController;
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

lv_font_t jetbrains_mono_76;

void Pinetime::Applications::Screens::Screen::RefreshTaskCallback(lv_task_t* task) {
  static_cast<Timer*>(task->user_data)->Refresh();
}

int main() {
  SystemTask systemTask;
  MotorController motor;
  Pinetime::Controllers::Timer timer {nullptr, nullptr};

  // A user reset before the 10-second auto-stop must release the timer wake lock.
  now = 0;
  timer.StartTimer(std::chrono::seconds(1));
  now = pdMS_TO_TICKS(1000) + 1;
  {
    Timer screen {timer, motor, systemTask};
    assert(motor.IsRinging());
    assert(systemTask.WakeLocksHeld() == 1);
    assert(systemTask.DisableSleepingMessages() == 1);

    screen.ToggleRunning();
    assert(!motor.IsRinging());
    assert(systemTask.WakeLocksHeld() == 0);
    assert(systemTask.EnableSleepingMessages() == 1);
    assert(!timer.GetTimerState().has_value());
  }

  // The ten-second auto-stop still releases the lock and leaves the timer ringing state visible.
  now = 0;
  timer.StartTimer(std::chrono::seconds(1));
  now = pdMS_TO_TICKS(1000) + pdMS_TO_TICKS(11000);
  {
    Timer screen {timer, motor, systemTask};
    assert(systemTask.WakeLocksHeld() == 1);
    screen.Refresh();
    assert(!motor.IsRinging());
    assert(systemTask.WakeLocksHeld() == 0);
    assert(timer.GetTimerState().has_value());
    assert(timer.GetTimerState()->expired);

    // The sixty-second auto-reset clears the expired timer without another wake-lock message.
    now = pdMS_TO_TICKS(1000) + pdMS_TO_TICKS(62000);
    screen.Refresh();
    assert(!timer.GetTimerState().has_value());
    assert(systemTask.WakeLocksHeld() == 0);
  }

  // Leaving a still-ringing screen relies on the WakeLock destructor to release it once.
  now = 0;
  timer.StartTimer(std::chrono::seconds(1));
  now = pdMS_TO_TICKS(2000);
  {
    Timer screen {timer, motor, systemTask};
    assert(systemTask.WakeLocksHeld() == 1);
  }
  assert(!motor.IsRinging());
  assert(systemTask.WakeLocksHeld() == 0);
  assert(systemTask.EnableSleepingMessages() == 3);

  // A running timer does not take a wake lock.
  now = 0;
  timer.StartTimer(std::chrono::seconds(10));
  {
    Timer screen {timer, motor, systemTask};
    assert(systemTask.WakeLocksHeld() == 0);
    screen.Refresh();
    assert(systemTask.WakeLocksHeld() == 0);
  }

  std::cout << "Timer wake-lock reset, auto-stop, auto-reset and destructor regressions passed\n";
}
