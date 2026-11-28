#pragma once

#include "FreeRTOS.h"

using TimerCallbackFunction_t = void (*)(void*);
using TimerHandle_t = struct FakeTimer*;

struct FakeTimer {
  TickType_t period = 0;
  TickType_t expiry = 0;
  bool active = false;
  void* id = nullptr;
  TimerCallbackFunction_t callback = nullptr;
};

inline TimerHandle_t xTimerCreate(const char*, TickType_t period, BaseType_t, void* id, TimerCallbackFunction_t callback) {
  auto* timer = new FakeTimer {};
  timer->period = period;
  timer->id = id;
  timer->callback = callback;
  return timer;
}

inline BaseType_t xTimerChangePeriod(TimerHandle_t timer, TickType_t period, TickType_t) {
  timer->period = period;
  if (timer->active) {
    timer->expiry = xTaskGetTickCount() + period;
  }
  return pdPASS;
}

inline BaseType_t xTimerStart(TimerHandle_t timer, TickType_t) {
  timer->active = true;
  timer->expiry = xTaskGetTickCount() + timer->period;
  return pdPASS;
}

inline BaseType_t xTimerStop(TimerHandle_t timer, TickType_t) {
  timer->active = false;
  return pdPASS;
}

inline BaseType_t xTimerIsTimerActive(TimerHandle_t timer) {
  // One-shot timers become inactive when their expiry is reached.
  if (timer->active && xTaskGetTickCount() >= timer->expiry) {
    timer->active = false;
  }
  return timer->active ? pdTRUE : pdFALSE;
}

inline TickType_t xTimerGetExpiryTime(TimerHandle_t timer) {
  return timer->expiry;
}

inline void* pvTimerGetTimerID(TimerHandle_t timer) {
  return timer->id;
}
