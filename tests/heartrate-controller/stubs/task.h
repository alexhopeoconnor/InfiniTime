#pragma once
#include <mutex>

inline std::mutex controllerMutex;
#define taskENTER_CRITICAL() controllerMutex.lock()
#define taskEXIT_CRITICAL()  controllerMutex.unlock()
