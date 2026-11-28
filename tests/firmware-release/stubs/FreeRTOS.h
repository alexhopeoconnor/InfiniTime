#pragma once

#include <cstdint>

using TickType_t = uint32_t;
using BaseType_t = int;
using TaskHandle_t = void*;
using QueueHandle_t = void*;

#define configTICK_RATE_HZ 1024
#define pdTRUE             1
#define pdFALSE            0
#define pdPASS             1
#define pdFAIL             0
#define portMAX_DELAY      UINT32_MAX
#define pdMS_TO_TICKS(ms)  static_cast<TickType_t>((static_cast<uint64_t>(ms) * configTICK_RATE_HZ) / 1000)

TickType_t xTaskGetTickCount();
void vTaskDelay(TickType_t ticks);
