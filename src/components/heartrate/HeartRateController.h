#pragma once

#include <array>
#include <atomic>
#include "components/heartrate/HeartRateSample.h"
#include <cstdint>
#include <FreeRTOS.h>
#include <components/ble/HeartRateService.h>
#ifdef ELIXIR_HR_STUDY
  #include <components/heartrate/HrStudyRecord.h>
#endif

namespace Pinetime {
  namespace Applications {
    class HeartRateTask;
  }

  namespace System {
    class SystemTask;
  }

  namespace Controllers {
#ifdef ELIXIR_HR_STUDY
    class ElixirHrStudyService;
#endif
    class HeartRateController {
    public:
      enum class States : uint8_t { Stopped, NotEnoughData, NoTouch, SignalUnstable, AmbientLight, SensorError, Running };
      enum class MeasurementMode : uint8_t { Idle, Background, Foreground };
      enum class ReadingStatus : uint8_t { Unavailable, Fresh, Stale };

      enum class Pause : uint8_t { Off, Docked, Waiting, Measuring };

      struct Reading {
        using States = HeartRateController::States;
        using ReadingStatus = HeartRateController::ReadingStatus;
        States state = States::Stopped;
        MeasurementMode mode = MeasurementMode::Idle;
        Pause pause = Pause::Off;
        bool eligible = false;
        TickType_t nextTick = 0;
        HeartRateSample latest {};
        // Newest first; only completed windows are retained.
        std::array<HeartRateSample, 8> history {};
        uint8_t historyCount = 0;

        States State() const {
          return state;
        }

        uint8_t HeartRate() const {
          return latest.latest;
        }

        uint32_t LastValidHeartRateAgeSeconds(TickType_t now) const {
          return eligible ? (now - latest.tick) / configTICK_RATE_HZ : 0;
        }

        ReadingStatus GetReadingStatus(TickType_t now) const {
          if (!eligible || now - latest.tick > pdMS_TO_TICKS(120000)) {
            return ReadingStatus::Unavailable;
          }
          return now - latest.tick <= pdMS_TO_TICKS(30000) ? ReadingStatus::Fresh : ReadingStatus::Stale;
        }
      };

      void Enable();
      void Disable();
      void OnBackgroundSettingsChanged();
      void SetStatus(States state);
      void SetSchedule(Pause reason, TickType_t nextTick = 0);
      void InvalidateSession();
      void Publish(const HeartRateSample& sample, bool live);
      void SetMeasurementMode(MeasurementMode mode);
      Reading Snapshot() const;
      uint8_t HeartRate() const;

      States State() const {
        return Snapshot().state;
      }

      MeasurementMode GetMeasurementMode() const {
        return Snapshot().mode;
      }

      bool HasValidHeartRate() const {
        return Snapshot().eligible;
      }

      TickType_t LastValidHeartRateTick() const {
        return Snapshot().latest.tick;
      }

      uint32_t LastValidHeartRateAgeSeconds(TickType_t now) const {
        return Snapshot().LastValidHeartRateAgeSeconds(now);
      }

      ReadingStatus GetReadingStatus(TickType_t now) const {
        return Snapshot().GetReadingStatus(now);
      }

      void SetHeartRateTask(Applications::HeartRateTask* task);
      void SetService(Pinetime::Controllers::HeartRateService* service);

#ifdef ELIXIR_HR_STUDY
      void SetStudyService(Pinetime::Controllers::ElixirHrStudyService* service);
      Pinetime::Controllers::ElixirHrStudyService* StudyService() const;
      HrStudyTransportState GetStudyTransportState() const;
      void RequestStudyStart(uint16_t durationSeconds);
      uint16_t RequestedStudyDurationSeconds() const;
      void RequestStudyStop();
      void RequestStudyFlush();
      void RequestStudyAcknowledgement();
#endif

    private:
      Applications::HeartRateTask* task = nullptr;
      Reading reading {};
      Pinetime::Controllers::HeartRateService* service = nullptr;
#ifdef ELIXIR_HR_STUDY
      Pinetime::Controllers::ElixirHrStudyService* studyService = nullptr;
      std::atomic_uint16_t studyRequestedDurationSeconds {0};
#endif
    };
  }
}
