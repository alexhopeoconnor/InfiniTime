#include <cassert>
#include <cstdint>
#include <iostream>
#include <limits>
#include <thread>
#include <atomic>

#include "components/heartrate/HeartRateController.h"

namespace {
  TickType_t testTick = 0;
}

TickType_t xTaskGetTickCount() {
  return testTick;
}

int main() {
  using Controller = Pinetime::Controllers::HeartRateController;
  using Status = Controller::ReadingStatus;
  using State = Controller::States;

  Controller controller;
  Pinetime::Controllers::HeartRateService service;
  controller.SetService(&service);
  assert(!controller.HasValidHeartRate());
  assert(controller.LastValidHeartRateAgeSeconds(999999) == 0);
  assert(controller.GetReadingStatus(999999) == Status::Unavailable);

  testTick = 50 * configTICK_RATE_HZ;
  controller.Publish({testTick, 1024, 72, 70, 68, 74, 3}, false);
  const auto firstTick = testTick;
  assert(controller.HasValidHeartRate());
  assert(service.notifications == 1);
  assert(controller.LastValidHeartRateAgeSeconds(firstTick + 34 * configTICK_RATE_HZ) == 34);
  assert(controller.GetReadingStatus(firstTick + 30 * configTICK_RATE_HZ) == Status::Fresh);
  assert(controller.GetReadingStatus(firstTick + 30 * configTICK_RATE_HZ + 1) == Status::Stale);
  assert(controller.GetReadingStatus(firstTick + 120 * configTICK_RATE_HZ) == Status::Stale);
  assert(controller.GetReadingStatus(firstTick + 120 * configTICK_RATE_HZ + 1) == Status::Unavailable);

  // An equal new estimate refreshes the age even though BLE suppresses duplicates.
  testTick += 40 * configTICK_RATE_HZ;
  controller.Publish({testTick, 1024, 72, 70, 68, 74, 3}, false);
  assert(controller.LastValidHeartRateTick() == testTick);
  assert(controller.LastValidHeartRateAgeSeconds(testTick) == 0);
  assert(controller.GetReadingStatus(testTick) == Status::Fresh);
  assert(service.notifications == 1);

  // Failed acquisitions retain a value but must not refresh its timestamp.
  const auto validTick = testTick;
  for (const auto state : {State::NotEnoughData, State::NoTouch, State::SignalUnstable, State::AmbientLight, State::SensorError}) {
    testTick += 30 * configTICK_RATE_HZ;
    controller.SetStatus(state);
    assert(controller.HeartRate() == 72);
    assert(controller.LastValidHeartRateTick() == validTick);
    assert(controller.State() == state);
  }
  assert(controller.LastValidHeartRateAgeSeconds(testTick) == 150);
  assert(controller.GetReadingStatus(testTick) == Status::Unavailable);
  assert(service.notifications == 1);

  // Tick rollover must not turn a recent reading into an expired one.
  testTick = std::numeric_limits<TickType_t>::max() - 5 * configTICK_RATE_HZ;
  controller.Publish({testTick, 1024, 73, 70, 68, 74, 3}, false);
  const TickType_t afterWrap = testTick + 34 * configTICK_RATE_HZ;
  assert(controller.LastValidHeartRateAgeSeconds(afterWrap) == 34);
  assert(controller.GetReadingStatus(afterWrap) == Status::Stale);
  assert(service.notifications == 2);

  controller.InvalidateSession();
  assert(!controller.Snapshot().eligible && controller.HeartRate() == 73);
  assert(controller.Snapshot().historyCount == 3);
  for (int i = 0; i < 10; ++i) {
    testTick += 30000;
    controller.Publish({testTick, 1024, 90, 80, 75, 90, 3}, false);
  }
  assert(service.lastBpm == 90);
  const auto before = controller.Snapshot();
  assert(before.historyCount == 8 && before.history.back().tick == testTick - 7 * 30000);
  controller.Publish({testTick + 1, 0, 95, 0, 0, 0, 1}, true);
  assert(controller.Snapshot().latest.latest == 95 && controller.Snapshot().history.front().tick == testTick);
  controller.Publish({testTick + 2, 1024, 95, 94, 90, 95, 3}, true);
  assert(controller.Snapshot().history.front().tick == testTick);
  controller.Publish({testTick + pdMS_TO_TICKS(30000), 1024, 97, 96, 92, 97, 3}, true);
  assert(controller.Snapshot().history.front().latest == 97);
  // Readers must see all fields from the same publication even during updates.
  std::atomic<bool> done {false};
  std::thread writer([&] {
    for (uint32_t i = 0; i < 20000; ++i) {
      const auto bpm = static_cast<uint8_t>(80 + i % 80);
      controller.Publish({i, 1024, bpm, bpm, bpm, bpm, 3}, false);
    }
    done.store(true);
  });
  while (!done.load()) {
    const auto snapshot = controller.Snapshot();
    assert(snapshot.latest.latest == snapshot.history.front().latest);
    assert(snapshot.latest.tick == snapshot.history.front().tick);
  }
  writer.join();
  std::cout << "Reading snapshot bytes: " << sizeof(Controller::Reading) << "\n";
  std::cout << "Heart-rate age, expiry, refresh, failure retention and tick rollover passed\n";
}
