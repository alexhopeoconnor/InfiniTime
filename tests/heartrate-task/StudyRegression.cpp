// ELIXIR_HR_STUDY profile regression: one accepted outcome per acquisition
// window and explicit durable-ack handling remain intact.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <deque>
#include <optional>
#include <vector>

#include <heartratetask/HeartRateTask.h>
#include <components/battery/BatteryController.h>
#include <components/ble/ElixirHrStudyService.h>
#include <components/heartrate/HeartRateController.h>
#include <components/motion/MotionController.h>
#include <drivers/Hrs3300.h>

using Pinetime::Applications::HeartRateTask;
using Messages = HeartRateTask::Messages;
using Controller = Pinetime::Controllers::HeartRateController;

namespace {
  struct EndRun {};

  struct Event {
    TickType_t at;
    Messages message;
  };

  TickType_t now = 0;
  TickType_t stopAt = 3000;
  std::deque<Event> events;

  void Reset() {
    now = 0;
    stopAt = 3000;
    events.clear();
    TestPpg::ResetTrace();
  }
}

TickType_t xTaskGetTickCount() {
  return now;
}

void vTaskDelay(TickType_t delay) {
  now += delay;
}

void TestYieldFromIsr(BaseType_t) {
}

BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t) {
  return pdPASS;
}

BaseType_t xQueueSendFromISR(QueueHandle_t, const void*, BaseType_t* woken) {
  *woken = pdTRUE;
  return pdPASS;
}

BaseType_t xQueueReceive(QueueHandle_t, void* destination, TickType_t delay) {
  const uint64_t deadline = static_cast<uint64_t>(now) + delay;
  if (!events.empty() && events.front().at <= deadline && events.front().at <= stopAt) {
    const auto event = events.front();
    events.pop_front();
    now = std::max(now, event.at);
    *static_cast<Messages*>(destination) = event.message;
    return pdTRUE;
  }
  if (deadline > stopAt) {
    throw EndRun {};
  }
  now = static_cast<TickType_t>(deadline);
  return pdFALSE;
}

int main() {
  Reset();
  events.push_back({0, Messages::StudyStart});
  events.push_back({0, Messages::Enable});
  events.push_back({1000, Messages::StudyAcknowledgement});

  Pinetime::Drivers::Hrs3300 sensor;
  Controller controller;
  Pinetime::Controllers::Settings settings;
  Pinetime::Controllers::Battery battery;
  Pinetime::Controllers::MotionController motion;
  Pinetime::Controllers::ElixirHrStudyService study;
  controller.studyService = &study;
  controller.requestedStudyDurationSeconds = 10;
  TestPpg::results = {75, 75, 75};

  HeartRateTask task {sensor, controller, settings, battery, motion};
  task.Start();
  try {
    task.Work();
  } catch (EndRun&) {
  }

  assert(study.sessionActive);
  assert(study.records.size() == 1);
  assert(study.records.front().bpm == 75);
  assert(study.records.front().outcome == static_cast<uint8_t>(Pinetime::Controllers::HrStudyOutcome::Accepted));
  assert(study.acknowledged);
  assert(!study.hasPendingAcknowledgement);
  for (const unsigned accepted : {0U, 1U, 2U, 3U}) {
    Reset();
    stopAt = 64000;
    events.push_back({0, Messages::StudyStart});
    events.push_back({62500, Messages::StudyAcknowledgement});
    Pinetime::Drivers::Hrs3300 scheduledSensor;
    Controller scheduledController;
    Pinetime::Controllers::Settings schedule;
    schedule.interval = 30;
    Pinetime::Controllers::ElixirHrStudyService retained;
    scheduledController.studyService = &retained;
    scheduledController.requestedStudyDurationSeconds = 90;
    TestPpg::results = {70, 75, 130};
    TestPpg::results.resize(accepted);
    HeartRateTask scheduled {scheduledSensor, scheduledController, schedule, battery, motion};
    scheduled.Start();
    try {
      scheduled.Work();
    } catch (EndRun&) {
    }
    assert(!retained.records.empty() && retained.acknowledged);
    const auto& first = retained.records.front();
    assert(first.sequence == 0);
    if (accepted == 3) {
      assert(first.outcome == static_cast<uint8_t>(Pinetime::Controllers::HrStudyOutcome::Accepted));
      assert(first.bpm == 130 && scheduledController.published.front().sample.median == 75);
    } else {
      assert(first.outcome == static_cast<uint8_t>(Pinetime::Controllers::HrStudyOutcome::SignalUnstable));
      assert(first.bpm == 0 && scheduledController.published.empty());
    }
  }
  // Sleep closes the old manual attempt as interrupted. The scheduled
  // attempt has a separate deadline, outcome and acknowledged sequence.
  Reset();
  stopAt = 68000;
  events.push_back({0, Messages::StudyStart});
  events.push_back({0, Messages::Enable});
  events.push_back({35000, Messages::GoToSleep});
  events.push_back({36000, Messages::StudyAcknowledgement});
  events.push_back({67000, Messages::StudyAcknowledgement});
  {
    Pinetime::Drivers::Hrs3300 transitionSensor;
    Controller transitionController;
    Pinetime::Controllers::Settings schedule;
    schedule.interval = 30;
    Pinetime::Controllers::ElixirHrStudyService retained;
    transitionController.studyService = &retained;
    transitionController.requestedStudyDurationSeconds = 90;
    HeartRateTask transition {transitionSensor, transitionController, schedule, battery, motion};
    transition.Start();
    try {
      transition.Work();
    } catch (EndRun&) {
    }
    assert(retained.records.size() == 2 && retained.acknowledged && !retained.hasPendingAcknowledgement);
    const auto& manual = retained.records[0];
    const auto& scheduled = retained.records[1];
    assert(manual.sequence == 0 && manual.watchTick == 35000 && manual.flags == 0x02);
    assert(manual.outcome == static_cast<uint8_t>(Pinetime::Controllers::HrStudyOutcome::Interrupted));
    assert(scheduled.sequence == 1 && scheduled.watchTick == 35200 + 30 * configTICK_RATE_HZ && scheduled.flags == 0x01);
    assert(scheduled.outcome == static_cast<uint8_t>(Pinetime::Controllers::HrStudyOutcome::SignalUnstable));
    assert(manual.bpm == 0 && scheduled.bpm == 0);
  }
  std::puts("HR study profile: accepted/interrupted outcomes, independent deadlines and acknowledgement passed");
}
