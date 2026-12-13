#pragma once
#include <cstdint>
#include <utility>
#include <vector>

#include "components/heartrate/HeartRateSample.h"

namespace Pinetime::Applications { class HeartRateTask; }
namespace Pinetime::Controllers {
#ifdef ELIXIR_HR_STUDY
  class ElixirHrStudyService;
#endif
  class HeartRateController {
  public:
    enum class States { NotEnoughData, Stopped, SensorError, AmbientLight, SignalUnstable, Running, NoTouch };
    enum class MeasurementMode { Background, Foreground, Idle };
    enum class Pause { Off, Docked, Waiting, Measuring };

    struct Published {
      HeartRateSample sample;
      bool live;
    };

    struct ScheduleEvent {
      Pause reason;
      TickType_t nextTick;
    };

    std::vector<Published> published;
    std::vector<States> statuses;
    std::vector<ScheduleEvent> schedules;
    unsigned invalidations = 0;

    States State() const {
      return statuses.empty() ? States::Stopped : statuses.back();
    }

    void SetHeartRateTask(Applications::HeartRateTask*) {
    }

    void SetStatus(States state) {
      statuses.push_back(state);
    }

    void SetSchedule(Pause reason, TickType_t nextTick = 0) {
      schedules.push_back({reason, nextTick});
    }

    void InvalidateSession() {
      ++invalidations;
    }

    void Publish(const HeartRateSample& sample, bool live) {
      published.push_back({sample, live});
      statuses.push_back(States::Running);
    }
    void SetMeasurementMode(MeasurementMode) {}

#ifdef ELIXIR_HR_STUDY
    ElixirHrStudyService* studyService = nullptr;
    uint16_t requestedStudyDurationSeconds = 0;

    void SetStudyService(ElixirHrStudyService* service) {
      studyService = service;
    }

    ElixirHrStudyService* StudyService() const {
      return studyService;
    }

    uint16_t RequestedStudyDurationSeconds() const {
      return requestedStudyDurationSeconds;
    }
#endif
  };
}
