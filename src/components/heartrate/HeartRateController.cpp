#include "components/heartrate/HeartRateController.h"
#include <task.h>
#include <heartratetask/HeartRateTask.h>
#include <systemtask/SystemTask.h>
#ifdef ELIXIR_HR_STUDY
  #include <components/ble/ElixirHrStudyService.h>
#endif

using namespace Pinetime::Controllers;

HeartRateController::Reading HeartRateController::Snapshot() const {
  taskENTER_CRITICAL();
  const auto copy = reading;
  taskEXIT_CRITICAL();
  return copy;
}

uint8_t HeartRateController::HeartRate() const {
  taskENTER_CRITICAL();
  const auto bpm = reading.latest.latest;
  taskEXIT_CRITICAL();
  return bpm;
}

void HeartRateController::Publish(const HeartRateSample& sample, bool live) {
  if (sample.latest == 0 || (sample.count != 3 && !(live && sample.count == 1))) {
    return;
  }

  taskENTER_CRITICAL();
  const bool changed = sample.latest != reading.latest.latest;
  reading.latest = sample;
  reading.eligible = true;
  reading.state = States::Running;
  if (sample.count == 3 && (!live || reading.historyCount == 0 || sample.tick - reading.history.front().tick >= pdMS_TO_TICKS(30000))) {
    if (reading.historyCount < reading.history.size()) {
      ++reading.historyCount;
    }
    for (size_t i = reading.historyCount - 1; i > 0; --i) {
      reading.history[i] = reading.history[i - 1];
    }
    reading.history.front() = sample;
  }
  auto* destination = service;
  taskEXIT_CRITICAL();

  if (changed && destination != nullptr) {
    destination->OnNewHeartRateValue(sample.latest);
  }
}

void HeartRateController::SetStatus(States newState) {
  taskENTER_CRITICAL();
  reading.state = newState;
  taskEXIT_CRITICAL();
}

void HeartRateController::SetSchedule(Pause reason, TickType_t nextTick) {
  taskENTER_CRITICAL();
  reading.pause = reason;
  reading.nextTick = nextTick;
  taskEXIT_CRITICAL();
}

void HeartRateController::InvalidateSession() {
  taskENTER_CRITICAL();
  reading.eligible = false;
  taskEXIT_CRITICAL();
}

void HeartRateController::SetMeasurementMode(MeasurementMode newMode) {
  taskENTER_CRITICAL();
  reading.mode = newMode;
  taskEXIT_CRITICAL();
}

void HeartRateController::Enable() {
  if (task != nullptr) {
    taskENTER_CRITICAL();
    reading.state = States::NotEnoughData;
    reading.mode = MeasurementMode::Foreground;
    taskEXIT_CRITICAL();
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::Enable);
  }
}

void HeartRateController::Disable() {
  if (task != nullptr) {
    taskENTER_CRITICAL();
    reading.state = States::Stopped;
    reading.mode = MeasurementMode::Idle;
    taskEXIT_CRITICAL();
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::Disable);
  }
}

void HeartRateController::OnBackgroundSettingsChanged() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::BackgroundSettingsChanged);
  }
}

void HeartRateController::SetHeartRateTask(Pinetime::Applications::HeartRateTask* task) {
  this->task = task;
}

void HeartRateController::SetService(Pinetime::Controllers::HeartRateService* service) {
  taskENTER_CRITICAL();
  this->service = service;
  taskEXIT_CRITICAL();
}

#ifdef ELIXIR_HR_STUDY
void HeartRateController::SetStudyService(Pinetime::Controllers::ElixirHrStudyService* service) {
  studyService = service;
}

Pinetime::Controllers::ElixirHrStudyService* HeartRateController::StudyService() const {
  return studyService;
}

HrStudyTransportState HeartRateController::GetStudyTransportState() const {
  return studyService == nullptr ? HrStudyTransportState::Off : studyService->TransportState();
}

void HeartRateController::RequestStudyStart(uint16_t durationSeconds) {
  if (task != nullptr) {
    studyRequestedDurationSeconds = durationSeconds;
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StudyStart);
  }
}

uint16_t HeartRateController::RequestedStudyDurationSeconds() const {
  return studyRequestedDurationSeconds.load();
}

void HeartRateController::RequestStudyStop() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StudyStop);
  }
}

void HeartRateController::RequestStudyFlush() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StudyFlush);
  }
}

void HeartRateController::RequestStudyAcknowledgement() {
  if (task != nullptr) {
    task->PushMessage(Pinetime::Applications::HeartRateTask::Messages::StudyAcknowledgement);
  }
}
#endif
