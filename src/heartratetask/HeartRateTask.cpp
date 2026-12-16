#include "heartratetask/HeartRateTask.h"
#include <drivers/Hrs3300.h>
#include <components/battery/BatteryController.h>
#include <components/heartrate/HeartRateController.h>
#ifdef ELIXIR_HR_STUDY
  #include <components/ble/ElixirHrStudyService.h>
  #include <components/motion/MotionController.h>
#endif
#include <algorithm>
#include <cstdlib>
#include <limits>

using namespace Pinetime::Applications;

namespace {
  constexpr TickType_t backgroundMeasurementTimeLimit = 30 * configTICK_RATE_HZ;

  inline bool in_isr() {
    return (SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk) != 0;
  }
}

std::optional<TickType_t> HeartRateTask::BackgroundMeasurementInterval() const {
  auto interval = settings.GetHeartRateBackgroundMeasurementInterval();
  if (!interval.has_value()) {
    return std::nullopt;
  }
  return interval.value() * configTICK_RATE_HZ;
}

bool HeartRateTask::BackgroundMeasurementNeeded() const {
  // The optical sensor cannot obtain a useful wrist signal on the charging
  // cradle. More importantly, a configured interval must not keep its LED on
  // while the watch is docked, including once the battery reports full.
  if (battery.IsPowerPresent()) {
    return false;
  }
  auto backgroundPeriod = BackgroundMeasurementInterval();
  if (!backgroundPeriod.has_value()) {
    return false;
  }
  return xTaskGetTickCount() - lastMeasurementTime >= backgroundPeriod.value();
};

TickType_t HeartRateTask::CurrentTaskDelay() {
  auto backgroundPeriod = BackgroundMeasurementInterval();
  TickType_t currentTime = xTaskGetTickCount();
  auto ClampToStudyCaptureDeadline = [this, currentTime](TickType_t delay) {
#ifdef ELIXIR_HR_STUDY
    if (studyCaptureActive) {
      const auto elapsed = currentTime - studyCaptureStartedAt;
      if (elapsed >= studyCaptureDuration) {
        return static_cast<TickType_t>(0);
      }
      return std::min(delay, studyCaptureDuration - elapsed);
    }
#endif
    return delay;
  };
  switch (state) {
    case States::Disabled:
      return ClampToStudyCaptureDeadline(portMAX_DELAY);
    case States::Waiting:
      // A power-state event wakes this task when the watch is removed from
      // the cradle. Do not poll or leave the HRS3300 enabled while docked.
      if (battery.IsPowerPresent()) {
        return ClampToStudyCaptureDeadline(portMAX_DELAY);
      }
      // Sleep until a new event if background measuring disabled
      if (!backgroundPeriod.has_value()) {
        return ClampToStudyCaptureDeadline(portMAX_DELAY);
      }
      // Sleep until the next background measurement
      if (currentTime - lastMeasurementTime < backgroundPeriod.value()) {
        return ClampToStudyCaptureDeadline(backgroundPeriod.value() - (currentTime - lastMeasurementTime));
      }
      // If one is due now, go straight away
      return ClampToStudyCaptureDeadline(0);
    case States::BackgroundMeasuring:
      if (backgroundPeriod.value_or(0) > 0) {
        const auto elapsed = currentTime - measurementStartTime;
        const TickType_t left = elapsed >= backgroundMeasurementTimeLimit ? 0 : backgroundMeasurementTimeLimit - elapsed;
        return ClampToStudyCaptureDeadline(std::min(left, samplingCadence.Delay(currentTime)));
      }
      [[fallthrough]];
    case States::ForegroundMeasuring:
      return ClampToStudyCaptureDeadline(samplingCadence.Delay(currentTime));
  }
  // Needed to keep dumb compiler happy, this is unreachable
  // Any new additions to States will cause the above switch statement not to compile, so this is safe
  return ClampToStudyCaptureDeadline(portMAX_DELAY);
}

HeartRateTask::HeartRateTask(Drivers::Hrs3300& heartRateSensor,
                             Controllers::HeartRateController& controller,
                             Controllers::Settings& settings,
                             const Controllers::Battery& battery
#ifdef ELIXIR_HR_STUDY
                             , Controllers::MotionController& motionController
#endif
                             )
  : heartRateSensor {heartRateSensor}, controller {controller}, settings {settings}, battery {battery}
#ifdef ELIXIR_HR_STUDY
    , motionController {motionController}
#endif
{
}

void HeartRateTask::Start() {
  messageQueue = xQueueCreate(10, 1);
  controller.SetHeartRateTask(this);

  if (pdPASS != xTaskCreate(HeartRateTask::Process, "Heartrate", 500, this, 1, &taskHandle)) {
    APP_ERROR_HANDLER(NRF_ERROR_NO_MEM);
  }
}

void HeartRateTask::Process(void* instance) {
  auto* app = static_cast<HeartRateTask*>(instance);
  app->Work();
}

void HeartRateTask::Work() {
  // measurementStartTime is always initialised before use by StartMeasurement
  // Need to initialise lastMeasurementTime so that the first background measurement happens at a reasonable time
  lastMeasurementTime = xTaskGetTickCount();
  valueCurrentlyShown = false;
  activeWindow.Reset();

  // A selected interval is an autonomous schedule. It must not require a
  // hidden first press of Start in the Heart Rate app.
  if (BackgroundMeasurementInterval().has_value() && !battery.IsPowerPresent()) {
    state = States::Waiting;
  }
  UpdateSchedule();

  while (true) {
#ifdef ELIXIR_HR_STUDY
    ExpireStudyCaptureIfNeeded(xTaskGetTickCount());
#endif
    TickType_t delay = CurrentTaskDelay();
    Messages msg {};
    States newState = state;

    if (xQueueReceive(messageQueue, &msg, delay) == pdTRUE) {
      switch (msg) {
        case Messages::GoToSleep:
          // Ignore power state changes when disabled
          if (state == States::Disabled) {
            break;
          }
          if (state == States::ForegroundMeasuring) {
            // A manual measurement belongs to the visible Heart Rate screen.
            // Screen sleep ends that request; a configured interval remains
            // independently armed for later background work.
            manualMeasurementRequested = false;
            controller.SetStatus(Controllers::HeartRateController::States::Stopped);
            activeWindow.Reset();
            if (BackgroundMeasurementNeeded()) {
              newState = States::BackgroundMeasuring;
            } else {
              newState = States::Waiting;
            }
          }
          break;
        case Messages::WakeUp:
          // Ignore power state changes when disabled
          if (state == States::Disabled) {
            break;
          }
          // A scheduled sample must not turn into continuous foreground
          // sampling whenever the screen wakes. Only a manual Start does so.
          if (manualMeasurementRequested && !battery.IsPowerPresent()) {
            newState = States::ForegroundMeasuring;
          }
          break;
        case Messages::Enable:
          // The standalone HR screen is excluded in ElixirTime, but retain
          // this guard for upstream callers and BLE paths: no optical sample
          // is allowed while external power is present.
          manualMeasurementRequested = !battery.IsPowerPresent();
          newState = manualMeasurementRequested ? States::ForegroundMeasuring : States::Disabled;
          valueCurrentlyShown = false;
          activeWindow.Reset();
          if (!manualMeasurementRequested) {
            controller.SetStatus(Controllers::HeartRateController::States::Stopped);
          }
          break;
        case Messages::Disable:
          manualMeasurementRequested = false;
          controller.SetStatus(Controllers::HeartRateController::States::Stopped);
          activeWindow.Reset();
          // The setting owns the autonomous schedule. Stop the current manual
          // sample, but keep a configured interval armed; choose Off in
          // Settings to disable automatic sampling.
          if (BackgroundMeasurementInterval().has_value()) {
            lastMeasurementTime = xTaskGetTickCount();
            newState = States::Waiting;
          } else {
            newState = States::Disabled;
          }
          break;
        case Messages::BackgroundSettingsChanged:
          controller.InvalidateSession();
          activeWindow.Reset();
          controller.SetStatus(Controllers::HeartRateController::States::Stopped);
          if (state == States::BackgroundMeasuring) {
            StopMeasurement();
            state = newState = States::Waiting;
          }
          if (battery.IsPowerPresent()) {
            manualMeasurementRequested = false;
            newState = States::Disabled;
          } else if (BackgroundMeasurementInterval().has_value()) {
            // Apply Off -> interval immediately, and end any old continuous
            // attempt promptly when the interval changes (including Live to a
            // finite schedule).  The new schedule starts from this moment.
            if (!manualMeasurementRequested) {
              lastMeasurementTime = xTaskGetTickCount();
              newState = States::Waiting;
            }
          } else if (!manualMeasurementRequested) {
            newState = States::Disabled;
          }
          break;
        case Messages::PowerStateChanged:
          controller.InvalidateSession();
          activeWindow.Reset();
          controller.SetStatus(Controllers::HeartRateController::States::Stopped);
          if (battery.IsPowerPresent()) {
            // Stop immediately on dock. A selected interval remains in
            // Settings but is intentionally suspended, not cleared.
            manualMeasurementRequested = false;
            newState = States::Disabled;
          } else if (BackgroundMeasurementInterval().has_value()) {
            // Begin a fresh interval after undocking; do not burn a sample
            // immediately because the previous deadline elapsed on the dock.
            lastMeasurementTime = xTaskGetTickCount();
            newState = States::Waiting;
          } else {
            newState = States::Disabled;
          }
          break;
#ifdef ELIXIR_HR_STUDY
        case Messages::StudyStart:
          activeWindow.Reset();
          studyBuffer.Clear();
          studySequence = 0;
          studySessionActive = true;
          studyCaptureActive = true;
          studyCaptureStartedAt = xTaskGetTickCount();
          studyCaptureDuration = static_cast<TickType_t>(controller.RequestedStudyDurationSeconds()) * configTICK_RATE_HZ;
          ResetStudyMeasurementStats();
          if (auto* studyService = controller.StudyService(); studyService != nullptr) {
            studyService->SetSessionActive(true);
          }
          break;
        case Messages::StudyStop:
          studySessionActive = false;
          studyCaptureActive = false;
          studyCaptureDuration = 0;
          studyBuffer.Clear();
          if (auto* studyService = controller.StudyService(); studyService != nullptr) {
            studyService->SetSessionActive(false);
          }
          break;
        case Messages::StudyFlush:
          DrainStudyBuffer();
          break;
        case Messages::StudyAcknowledgement:
          if (auto* studyService = controller.StudyService(); studyService != nullptr) {
            uint32_t sequence = 0;
            if (studyService->ConsumeAcknowledgement(sequence)) {
              const auto* record = studyBuffer.Front();
              const bool accepted = record != nullptr && record->sequence == sequence;
              if (accepted) {
                studyBuffer.PopFront();
              }
              studyService->CompleteAcknowledgement(accepted);
              if (accepted) {
                DrainStudyBuffer();
              }
            }
          }
          break;
#endif
      }
    }
    // Defend against a power transition racing the scheduler message. The
    // normal PowerStateChanged path above wakes an idle task immediately.
    if (battery.IsPowerPresent() &&
        (newState == States::ForegroundMeasuring || newState == States::BackgroundMeasuring)) {
      manualMeasurementRequested = false;
      controller.InvalidateSession();
      controller.SetStatus(Controllers::HeartRateController::States::Stopped);
      newState = States::Disabled;
    }
    if (newState == States::Waiting && BackgroundMeasurementNeeded()) {
      newState = States::BackgroundMeasuring;
    } else if (newState == States::BackgroundMeasuring && !BackgroundMeasurementInterval().has_value()) {
      newState = States::Disabled;
    }

    // A change between foreground and background also starts a new attempt.
    // Do not carry a manual measurement's old deadline or PPG state into the
    // finite background schedule when the display sleeps.
    if (newState != state) {
      if (state == States::ForegroundMeasuring || state == States::BackgroundMeasuring) {
        StopMeasurement();
      }
      if (newState == States::ForegroundMeasuring || newState == States::BackgroundMeasuring) {
        StartMeasurement();
      }
    }
    state = newState;
    UpdateMeasurementMode();
    UpdateSchedule();

    if (state == States::ForegroundMeasuring || state == States::BackgroundMeasuring) {
      const auto now = xTaskGetTickCount();
      if (FinishIfTimedOut(now)) {
        continue;
      }
      if (samplingCadence.Delay(now) == 0) {
        samplingCadence.Sampled(now);
        HandleSensorData();
      }
    }
  }
}

void HeartRateTask::PushMessage(HeartRateTask::Messages msg) {
  if (in_isr()) {
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    xQueueSendFromISR(messageQueue, &msg, &xHigherPriorityTaskWoken);
    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
  } else {
    // BLE controls run in task context. Keep this non-blocking so a full HR
    // queue cannot stall the caller, while using the appropriate RTOS API.
    xQueueSend(messageQueue, &msg, 0);
  }
}

void HeartRateTask::StartMeasurement() {
  controller.SetStatus(Controllers::HeartRateController::States::NotEnoughData);
  controller.SetSchedule(Controllers::HeartRateController::Pause::Measuring);
  activeWindow.Reset();
  valueCurrentlyShown = false;
  heartRateSensor.Enable();
  ppg.Reset(true);
  vTaskDelay(100);
  measurementStartTime = xTaskGetTickCount();
  samplingCadence.Start(measurementStartTime);
#ifdef ELIXIR_HR_STUDY
  ResetStudyMeasurementStats();
#endif
}

void HeartRateTask::StopMeasurement() {
#ifdef ELIXIR_HR_STUDY
  if (!studyWindowReported) {
    ReportStudyOutcome(Controllers::HrStudyOutcome::Interrupted, 0);
  }
#endif
  heartRateSensor.Disable();
  ppg.Reset(true);
  activeWindow.Reset();
  vTaskDelay(100);
}

void HeartRateTask::UpdateMeasurementMode() {
  switch (state) {
    case States::BackgroundMeasuring:
      controller.SetMeasurementMode(Controllers::HeartRateController::MeasurementMode::Background);
      break;
    case States::ForegroundMeasuring:
      controller.SetMeasurementMode(Controllers::HeartRateController::MeasurementMode::Foreground);
      break;
    case States::Disabled:
    case States::Waiting:
      controller.SetMeasurementMode(Controllers::HeartRateController::MeasurementMode::Idle);
      break;
  }
}

bool HeartRateTask::ScheduledAttempt() const {
  return state == States::BackgroundMeasuring && BackgroundMeasurementInterval().value_or(0) > 0;
}

void HeartRateTask::FinishScheduledAttempt(TickType_t nextPeriodStartsAt) {
  lastMeasurementTime = nextPeriodStartsAt;
  StopMeasurement();
  state = States::Waiting;
  UpdateMeasurementMode();
  UpdateSchedule();
}

void HeartRateTask::UpdateSchedule() {
  using Pause = Controllers::HeartRateController::Pause;
  if (battery.IsPowerPresent()) {
    controller.SetSchedule(Pause::Docked);
    return;
  }

  switch (state) {
    case States::BackgroundMeasuring:
    case States::ForegroundMeasuring:
      controller.SetSchedule(Pause::Measuring);
      break;
    case States::Waiting: {
      const auto period = BackgroundMeasurementInterval();
      if (period.has_value()) {
        controller.SetSchedule(Pause::Waiting, lastMeasurementTime + period.value());
      } else {
        controller.SetSchedule(Pause::Off);
      }
      break;
    }
    case States::Disabled:
      controller.SetSchedule(Pause::Off);
      break;
  }
}

void HeartRateTask::HandleSensorData() {
  auto sensorData = heartRateSensor.ReadHrsAls();
  if (!sensorData.valid) {
    // A failed I2C read is not a PPG sample. Do not feed arbitrary bytes to
    // the estimator or replace a verified previous reading with a fake zero.
    ppg.Reset(true);
    activeWindow.Reset();
    controller.SetStatus(Controllers::HeartRateController::States::SensorError);
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::SensorError;
#endif
    valueCurrentlyShown = false;
    FinishIfTimedOut(xTaskGetTickCount());
    return;
  }

#ifdef ELIXIR_HR_STUDY
  CaptureStudySensorSample(sensorData.hrs, sensorData.als);
#endif

  int8_t ambient = ppg.Preprocess(sensorData.hrs, sensorData.als);
  const auto ppgResult = ppg.HeartRate();
  const int bpm = ppgResult.bpm;
  const bool analyzed = ppgResult.analyzed;
  const bool freshPeak = ppgResult.freshPeak;

  // Ambient light detected
  if (ambient > 0) {
    // Reset all DAQ buffers
    ppg.Reset(true);
    activeWindow.Reset();
    controller.SetStatus(Controllers::HeartRateController::States::AmbientLight);
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::AmbientLight;
#endif
    valueCurrentlyShown = false;
    FinishIfTimedOut(xTaskGetTickCount());
    return;
  }

  // The read/FFT may itself have crossed the 30-second deadline.  Check again
  // before accepting a result so every return path honours the deadline.
  const auto analyzedAt = xTaskGetTickCount();
  if (FinishIfTimedOut(analyzedAt)) {
    return;
  }

  if (bpm == -1) {
    // Reset all DAQ buffers except HRS buffer
    ppg.Reset(false);
    activeWindow.Reset();
    // The spectrum was not usable. Preserve any previous verified reading
    // while making the acquisition failure visible to the user.
    controller.SetStatus(Controllers::HeartRateController::States::SignalUnstable);
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::SignalUnstable;
#endif
    valueCurrentlyShown = false;
    return;
  }

  if (bpm == -2) {
    // Not enough data
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::NotEnoughData;
#endif
    if (!valueCurrentlyShown) {
      controller.SetStatus(Controllers::HeartRateController::States::NotEnoughData);
    }
    return;
  }

  if (analyzed && !freshPeak) {
    // HeartRateAverage can retain an older positive value when the current
    // spectrum has no peak.  It must not count toward the fresh window or be
    // published as a current reading.
    activeWindow.Reset();
    controller.SetStatus(Controllers::HeartRateController::States::SignalUnstable);
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::SignalUnstable;
#endif
    valueCurrentlyShown = false;
    return;
  }

  if (!analyzed || !freshPeak || bpm <= 0) {
    return;
  }

  const bool scheduled = ScheduledAttempt();
  const auto latest = static_cast<uint8_t>(bpm);
  const bool complete = state == States::BackgroundMeasuring && activeWindow.Add(analyzedAt, latest);
  if (scheduled && !complete) {
#ifdef ELIXIR_HR_STUDY
    studyLastOutcome = Controllers::HrStudyOutcome::NotEnoughData;
#endif
    controller.SetStatus(Controllers::HeartRateController::States::NotEnoughData);
    return;
  }
  const Controllers::HeartRateSample single {analyzedAt, 0, latest, 0, 0, 0, 1};
  controller.Publish(complete ? activeWindow.Sample() : single, !scheduled);
  valueCurrentlyShown = true;
#ifdef ELIXIR_HR_STUDY
  ReportStudyOutcome(Controllers::HrStudyOutcome::Accepted, latest);
#endif
  if (scheduled) {
    FinishScheduledAttempt(measurementStartTime);
  } else {
    lastMeasurementTime = analyzedAt;
  }
}

bool HeartRateTask::FinishIfTimedOut(TickType_t now) {
  if (!ScheduledAttempt() || now - measurementStartTime < backgroundMeasurementTimeLimit) {
    return false;
  }
  using Status = Controllers::HeartRateController::States;
  if (controller.State() == Status::NotEnoughData) {
    controller.SetStatus(Status::SignalUnstable);
  }
#ifdef ELIXIR_HR_STUDY
  if (studyLastOutcome == Controllers::HrStudyOutcome::NotEnoughData) {
    studyLastOutcome = Controllers::HrStudyOutcome::SignalUnstable;
  }
  ReportStudyOutcome(studyLastOutcome, 0);
#endif
  const auto period = BackgroundMeasurementInterval().value_or(0);
  FinishScheduledAttempt(period > backgroundMeasurementTimeLimit ? measurementStartTime : now);
  return true;
}

#ifdef ELIXIR_HR_STUDY
void HeartRateTask::ResetStudyMeasurementStats() {
  studyPpgSum = 0;
  studyPpgMin = std::numeric_limits<uint16_t>::max();
  studyPpgMax = 0;
  studyPpgSamples = 0;
  studyMotionLevel = 0;
  studyAmbientLevel = 0;
  studyStepStart = motionController.NbSteps();
  studyWindowReported = false;
  studyLastOutcome = Controllers::HrStudyOutcome::NotEnoughData;
}

void HeartRateTask::CaptureStudySensorSample(uint16_t hrs, uint16_t als) {
  studyPpgSum += hrs;
  studyPpgMin = std::min(studyPpgMin, hrs);
  studyPpgMax = std::max(studyPpgMax, hrs);
  studyPpgSamples++;
  studyAmbientLevel = std::max(studyAmbientLevel, static_cast<uint8_t>(std::min<uint16_t>(255, als >> 8)));

  const auto shakeSpeed = motionController.CurrentShakeSpeed();
  if (shakeSpeed > 0) {
    studyMotionLevel = std::max(studyMotionLevel, static_cast<uint16_t>(std::min<int32_t>(shakeSpeed, UINT16_MAX)));
  }
}

void HeartRateTask::ReportStudyOutcome(Controllers::HrStudyOutcome outcome, uint8_t bpm) {
  if (!studyCaptureActive || studyWindowReported) {
    return;
  }

  Controllers::HrStudyRecord record {};
  record.sequence = studySequence++;
  record.watchTick = xTaskGetTickCount();
  record.ppgMean = studyPpgSamples == 0 ? 0 : static_cast<uint16_t>(studyPpgSum / studyPpgSamples);
  record.ppgRange = studyPpgSamples == 0 ? 0 : static_cast<uint16_t>(studyPpgMax - studyPpgMin);
  record.motionLevel = studyMotionLevel;
  record.bpm = bpm;
  record.outcome = static_cast<uint8_t>(outcome);
  record.flags = state == States::BackgroundMeasuring ? 0x01 : 0x02;
  if (battery.IsPowerPresent()) {
    record.flags |= 0x04;
  }
  const auto stepDelta = motionController.NbSteps() - studyStepStart;
  record.stepDelta = static_cast<uint8_t>(std::min<uint32_t>(stepDelta, UINT8_MAX));
  record.ambientLevel = studyAmbientLevel;
  record.profileDrive = 0; // baseline estimator; PPGv2 assigns its own profile value.

  studyBuffer.Push(record);
  studyWindowReported = true;
  DrainStudyBuffer();
}

void HeartRateTask::DrainStudyBuffer() {
  if (!studySessionActive || studyBuffer.Empty()) {
    return;
  }
  if (auto* studyService = controller.StudyService(); studyService != nullptr) {
    if (const auto* record = studyBuffer.Front(); record != nullptr) {
      studyService->TryIndicate(*record);
    }
  }
}

void HeartRateTask::ExpireStudyCaptureIfNeeded(TickType_t now) {
  if (!studyCaptureActive || now - studyCaptureStartedAt < studyCaptureDuration) {
    return;
  }

  studyCaptureActive = false;
  if (auto* studyService = controller.StudyService(); studyService != nullptr) {
    studyService->SetCaptureComplete(true);
  }
}
#endif
