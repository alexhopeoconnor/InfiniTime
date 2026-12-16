// Compile the production HeartRateTask against deterministic RTOS, sensor,
// estimator, and controller fakes. These check task orchestration; the real
// estimator has its own numerical regressions.
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <deque>
#include <optional>
#include <vector>

#include <heartratetask/HeartRateTask.h>
#include <heartratetask/HeartRateWindow.h>
#include <components/battery/BatteryController.h>
#include <components/heartrate/HeartRateController.h>
#include <drivers/Hrs3300.h>

using Pinetime::Applications::HeartRateTask;
using Pinetime::Applications::HeartRateWindow;
using Messages = HeartRateTask::Messages;
using Controller = Pinetime::Controllers::HeartRateController;

namespace {
  struct EndRun {};

  struct Event {
    TickType_t at;
    Messages message;
    std::optional<uint32_t> interval;
    std::optional<bool> powered {};
  };
  TickType_t now = 0;
  TickType_t stopAt = 700;
  bool interruptContext = false;
  unsigned taskSends = 0;
  unsigned isrSends = 0;
  unsigned isrYields = 0;
  std::deque<Event> events;
  Pinetime::Controllers::Settings* activeSettings = nullptr;
  Pinetime::Controllers::Battery* activeBattery = nullptr;

  void Reset() {
    now = 0;
    stopAt = 700;
    interruptContext = false;
    SCB->ICSR = 0;
    taskSends = isrSends = isrYields = 0;
    events.clear();
    activeSettings = nullptr;
    activeBattery = nullptr;
    TestPpg::ResetTrace();
  }

  void Run(HeartRateTask& task) {
    task.Start();
    try {
      task.Work();
    } catch (EndRun&) {
    }
  }

  std::vector<TickType_t> Measure(bool messages, TickType_t readCost = 0) {
    Reset();
    events.push_back({0, Messages::Enable, std::nullopt});
    if (messages) {
      for (TickType_t tick = 101; tick < stopAt; ++tick) {
        events.push_back({tick, Messages::WakeUp, std::nullopt});
      }
    }
    Pinetime::Drivers::Hrs3300 sensor;
    sensor.readCost = readCost;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    return sensor.reads;
  }

  template <typename T>
  bool HasStatus(const T& values, Controller::States state) {
    return std::find(values.begin(), values.end(), state) != values.end();
  }

  template <typename T>
  bool HasPause(const T& values, Controller::Pause pause) {
    return std::any_of(values.begin(), values.end(), [pause](const auto& event) {
      return event.reason == pause;
    });
  }

  const Controller::Published* FirstLiveComplete(const Controller& controller) {
    for (const auto& published : controller.published) {
      if (published.live && published.sample.count == 3) {
        return &published;
      }
    }
    return nullptr;
  }
}

TickType_t xTaskGetTickCount() {
  return now;
}

void vTaskDelay(TickType_t delay) {
  now += delay;
}

void TestYieldFromIsr(BaseType_t) {
  ++isrYields;
}

BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t delay) {
  assert(!interruptContext && delay == 0);
  ++taskSends;
  return pdPASS;
}

BaseType_t xQueueSendFromISR(QueueHandle_t, const void*, BaseType_t* woken) {
  assert(interruptContext);
  *woken = pdTRUE;
  ++isrSends;
  return pdPASS;
}

BaseType_t xQueueReceive(QueueHandle_t, void* destination, TickType_t delay) {
  const uint64_t deadline = static_cast<uint64_t>(now) + delay;
  if (!events.empty() && events.front().at <= deadline && events.front().at <= stopAt) {
    const auto event = events.front();
    events.pop_front();
    now = std::max(now, event.at);
    if (event.message == Messages::BackgroundSettingsChanged && activeSettings != nullptr) {
      activeSettings->interval = event.interval;
    }
    if (event.powered.has_value() && activeBattery != nullptr) {
      activeBattery->powered = event.powered.value();
    }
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
  const std::vector<TickType_t> expected {100, 202, 305, 407, 510, 612};
  assert(Measure(false) == expected);
  assert(Measure(true) == expected); // A message every tick must not accelerate DAQ.
  assert(Measure(true, 7) == expected); // Sensor/processing time is inside the period.
  assert((Measure(false, 200) == std::vector<TickType_t> {100, 300, 500, 700}));

  Pinetime::Applications::SamplingCadence<1024, 100> cadence;
  cadence.Start(UINT32_MAX - 10);
  cadence.Sampled(UINT32_MAX - 10);
  assert(cadence.Delay(0) == 91); // Tick wrap is unsigned elapsed time.
  assert(cadence.Delay(91) == 0);
  cadence.Sampled(91);
  assert(cadence.Delay(1000) == 0); // A long scheduler stall produces one due read.
  cadence.Sampled(1000);
  assert(cadence.Delay(1000) >= 102); // No immediate catch-up read.
  cadence.Start(0);
  uint32_t tick = 0;
  for (unsigned sample = 0; sample < 100000; ++sample) {
    cadence.Sampled(tick);
    tick += cadence.Delay(tick);
  }
  assert(tick == 10240000); // Fractional ticks retain exactly 10 Hz over time.

  // The window helper keeps one-shot and rolling semantics, including wrap.
  {
    HeartRateWindow window;
    window.Reset();
    assert(!window.Add(UINT32_MAX - 100, 60));
    assert(!window.Add(UINT32_MAX - 50, 62));
    assert(window.Add(10, 64));
    const auto sample = window.Sample();
    assert(sample.latest == 64 && sample.median == 62 && sample.minimum == 60 && sample.maximum == 64);
    assert(sample.spanTicks == 111 && sample.count == 3);

    window.Reset();
    assert(!window.Add(0, 60));
    assert(!window.Add(2 * configTICK_RATE_HZ + 1, 70));
    assert(window.Count() == 1); // A gap longer than two seconds starts over.
    assert(!window.Add(2 * configTICK_RATE_HZ + 2, 72));
    assert(window.Add(2 * configTICK_RATE_HZ + 3, 74));
    assert(window.Sample().latest == 74 && window.Sample().median == 72);
  }

  // Foreground remains unbounded past the scheduled 30-second deadline.
  Reset();
  events.push_back({0, Messages::Enable, std::nullopt});
  stopAt = 35000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results.assign(400, 0);
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(sensor.reads.size() > 300);
    assert(sensor.enables == 1 && sensor.disables == 0);
    assert(controller.published.empty());
  }

  // Failure sentinels never wrap into a published BPM.
  Reset();
  events.push_back({0, Messages::Enable, std::nullopt});
  TestPpg::results = {-1, -2, 0, 75};
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.size() == 1);
    assert(controller.published.front().live);
    assert(controller.published.front().sample.latest == 75);
    assert(TestPpg::partialResets == 1);
  }

  // Task and ISR queue dispatch remain distinct.
  Reset();
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    HeartRateTask task {sensor, controller, settings, battery};
    task.PushMessage(Messages::WakeUp);
    interruptContext = true;
    SCB->ICSR = 1;
    task.PushMessage(Messages::WakeUp);
    assert(taskSends == 1 && isrSends == 1 && isrYields == 1);
  }

  // A docked watch must not enable or read the sensor before the first sample.
  Reset();
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    battery.powered = true;
    activeSettings = &settings;
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(sensor.reads.empty() && sensor.enables == 0);
    assert(controller.published.empty());
    assert(HasPause(controller.schedules, Controller::Pause::Docked));
  }

  // Sleep ends a manual attempt and gives the due scheduled attempt its own
  // sensor reset, warmup/status and complete 30-second deadline.
  Reset();
  {
    constexpr TickType_t sleepAt = 35000;
    constexpr TickType_t restartedAt = sleepAt + 200; // Stop and start settling.
    constexpr TickType_t deadline = restartedAt + 30 * configTICK_RATE_HZ;
    stopAt = deadline + 101;
    events.push_back({0, Messages::Enable, std::nullopt});
    events.push_back({sleepAt, Messages::GoToSleep, std::nullopt});
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    TestPpg::results = {75}; // One manual reading, then no fresh signal.
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(sensor.enables == 2 && sensor.disables == 2);
    assert(std::find(sensor.reads.begin(), sensor.reads.end(), restartedAt) != sensor.reads.end());
    assert(sensor.reads.back() < deadline && sensor.reads.back() >= deadline - 103);
    assert(controller.published.size() == 1 && controller.published.front().live);
    const auto stopped = std::find(controller.statuses.begin(), controller.statuses.end(), Controller::States::Stopped);
    assert(stopped != controller.statuses.end() && stopped + 1 != controller.statuses.end());
    assert(*(stopped + 1) == Controller::States::NotEnoughData);
    assert(controller.State() == Controller::States::SignalUnstable);
    assert(controller.schedules.back().reason == Controller::Pause::Waiting);
  }

  // Docking interrupts finite and Live acquisition. Undocking re-arms the
  // selected interval and never reuses a pre-dock partial window.
  for (const uint32_t seconds : {0U, 30U}) {
    Reset();
    const TickType_t period = seconds * configTICK_RATE_HZ;
    const TickType_t dockAt = period + 300; // Two readings, not a full window.
    const TickType_t undockAt = dockAt + 1000;
    const TickType_t restartedAt = undockAt + period + 100;
    stopAt = restartedAt + 250;
    events.push_back({dockAt, Messages::PowerStateChanged, std::nullopt, true});
    events.push_back({undockAt, Messages::PowerStateChanged, std::nullopt, false});
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = seconds;
    Pinetime::Controllers::Battery battery;
    activeBattery = &battery;
    TestPpg::results.assign(20, 75);
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(settings.interval == seconds && controller.invalidations == 2);
    assert(sensor.enables == 2 && sensor.disables == (seconds == 0 ? 1U : 2U));
    assert(sensor.reads.size() == 5 && sensor.reads[2] == restartedAt);
    assert(std::none_of(sensor.reads.begin(), sensor.reads.end(), [dockAt, restartedAt](TickType_t tick) {
      return tick >= dockAt && tick < restartedAt;
    }));
    assert(HasPause(controller.schedules, Controller::Pause::Docked));
    if (seconds == 0) {
      assert(controller.published.size() == 5);
      assert(controller.published[2].sample.count == 1);
    } else {
      assert(controller.published.size() == 1 && !controller.published.front().live);
      assert(controller.published.front().sample.tick == restartedAt + 205);
      assert(HasPause(controller.schedules, Controller::Pause::Waiting));
    }
    assert(controller.published.back().sample.count == 3);
    assert(controller.published.back().sample.spanTicks == 205);
  }

  // A scheduled sample requires three consecutive fresh analyses and publishes
  // the latest baseline with a median summary.
  Reset();
  stopAt = 32000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {60, 120, 180};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(sensor.reads.size() == 3);
    assert(sensor.enables == 1 && sensor.disables == 1);
    assert(controller.published.size() == 1);
    const auto& sample = controller.published.front().sample;
    assert(!controller.published.front().live);
    assert(sample.latest == 180 && sample.median == 120 && sample.minimum == 60 && sample.maximum == 180);
    assert(sample.count == 3 && sample.spanTicks <= 2 * configTICK_RATE_HZ);
    assert(HasStatus(controller.statuses, Controller::States::Running));
    assert(HasPause(controller.schedules, Controller::Pause::Waiting));
  }

  // Counting fresh analyses, not every 100 ms poll: only calls 0, 5 and 10
  // contribute, while the sensor was read eleven times.
  Reset();
  stopAt = 32000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::analysisInterval = 5;
    TestPpg::results = {75, 75, 75};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(sensor.reads.size() == 11);
    assert(controller.published.size() == 1);
    assert(controller.published.front().sample.count == 3);
  }

  // Live publishes a rolling count=3 sample after the first three analyses and
  // must not be cut off by the 30-second scheduled deadline.
  Reset();
  stopAt = 35000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 0;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    for (int i = 0; i < 400; ++i) {
      TestPpg::results.push_back(static_cast<int>(80 + (i % 5)));
    }
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    const auto* complete = FirstLiveComplete(controller);
    assert(complete != nullptr);
    assert(complete->sample.count == 3);
    assert(complete->sample.median >= 80 && complete->sample.median <= 84);
    assert(complete->sample.spanTicks <= 2 * configTICK_RATE_HZ);
    unsigned liveCompleteCount = 0;
    for (const auto& published : controller.published) {
      if (published.live && published.sample.count == 3) {
        ++liveCompleteCount;
      }
    }
    assert(liveCompleteCount > 1); // Rolling, not a one-shot burst.
    assert(sensor.enables == 1 && sensor.disables == 0);
    assert(sensor.reads.size() > 300);
    assert(HasPause(controller.schedules, Controller::Pause::Measuring));
  }

  // Partial scheduled windows do not publish and leave an explicit failure
  // beside the Waiting schedule.
  Reset();
  stopAt = 65000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {75, 75};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.empty());
    assert(sensor.enables == 1 && sensor.disables == 1);
    assert(HasStatus(controller.statuses, Controller::States::SignalUnstable));
    assert(HasPause(controller.schedules, Controller::Pause::Waiting));
  }

  // A retained positive average with no current peak is not fresh, never
  // counts toward the window, and cannot bypass the deadline.
  Reset();
  stopAt = 65000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {75, 75, 75};
    TestPpg::freshFlags = {false, false, false};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.empty());
    assert(HasStatus(controller.statuses, Controller::States::SignalUnstable));
    assert(HasPause(controller.schedules, Controller::Pause::Waiting));
  }

  // A sensor read failure resets the active collection: two fresh analyses,
  // a failed read, then two more must not complete a window.
  Reset();
  stopAt = 65000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    sensor.invalidReads = {2};
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {75, 75, 75, 75};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.empty());
    assert(HasStatus(controller.statuses, Controller::States::SensorError));
  }

  // Ambient light likewise resets the partial collection.
  Reset();
  stopAt = 65000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {75, 75, 75, 75, 75};
    TestPpg::ambientResults = {0, 0, 1, 0, 0};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.empty());
    assert(HasStatus(controller.statuses, Controller::States::AmbientLight));
  }

  // A blocking sensor read can cross the deadline after the pre-read check.
  Reset();
  stopAt = 70000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    sensor.readCost = 31 * configTICK_RATE_HZ;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 30;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results = {75};
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.empty());
    assert(sensor.reads.size() == 1);
    assert(HasStatus(controller.statuses, Controller::States::SignalUnstable));
    assert(HasPause(controller.schedules, Controller::Pause::Waiting));
  }

  // Switching from Live to a finite schedule ends the old continuous attempt.
  Reset();
  stopAt = 45000;
  {
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 0;
    Pinetime::Controllers::Battery battery;
    activeSettings = &settings;
    TestPpg::results.assign(400, 75);
    events.push_back({35000, Messages::BackgroundSettingsChanged, 30});
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.invalidations == 1);
    assert(sensor.enables == 1 && sensor.disables == 1);
    assert(sensor.reads.back() <= 35000);
    assert(HasPause(controller.schedules, Controller::Pause::Waiting));
  }

  // Changing a finite interval or selecting Off discards an in-flight
  // partial window. A new interval begins at the settings change.
  for (const bool turnOff : {false, true}) {
    Reset();
    constexpr TickType_t changeAt = 60 * configTICK_RATE_HZ + 300;
    constexpr TickType_t restartedAt = changeAt + 200 + 30 * configTICK_RATE_HZ;
    stopAt = restartedAt + 250;
    events.push_back({changeAt, Messages::BackgroundSettingsChanged, turnOff ? std::nullopt : std::optional<uint32_t> {30}});
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = 60;
    activeSettings = &settings;
    Pinetime::Controllers::Battery battery;
    TestPpg::results.assign(5, 75);
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.invalidations == 1);
    if (turnOff) {
      assert(sensor.reads.size() == 2 && sensor.enables == 1 && sensor.disables == 1);
      assert(controller.published.empty() && !settings.interval.has_value());
      assert(controller.schedules.back().reason == Controller::Pause::Off);
    } else {
      assert(sensor.reads.size() == 5 && sensor.enables == 2 && sensor.disables == 2);
      assert(sensor.reads[2] == restartedAt && settings.interval == 30);
      assert(controller.published.size() == 1);
      assert(controller.published.front().sample.tick == restartedAt + 205);
    }
  }

  for (const uint32_t seconds : {30U, 60U, 300U, 600U, 1800U}) {
    Reset();
    const TickType_t period = seconds * configTICK_RATE_HZ;
    stopAt = 2 * period + 1000;
    Pinetime::Drivers::Hrs3300 sensor;
    Controller controller;
    Pinetime::Controllers::Settings settings;
    settings.interval = seconds;
    Pinetime::Controllers::Battery battery;
    TestPpg::results.assign(6, 80);
    HeartRateTask task {sensor, controller, settings, battery};
    Run(task);
    assert(controller.published.size() == 2);
    assert(sensor.reads.front() == period + 100);
    assert(sensor.reads[3] == 2 * (period + 100));
  }

  std::puts("HeartRateTask regressions passed: cadence, wrap, ISR, pre-dock, window, polling, Live, step/median, partial, stale, "
            "sensor/ambient, read-deadline, switch, sleep/restart, dock/undock");
}
