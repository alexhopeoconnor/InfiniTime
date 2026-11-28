#pragma once

#include <lvgl/lvgl.h>

namespace Pinetime::Applications::Widgets {
  class Counter {
  public:
    Counter(int min, int max, lv_font_t&) : min {min}, max {max} {
    }

    void Create() {
    }

    void SetValue(int newValue) {
      value = newValue;
    }

    void HideControls() {
    }

    void ShowControls() {
    }

    int GetValue() const {
      return value;
    }

    lv_obj_t* GetObject() const {
      static lv_obj_t object {};
      return &object;
    }

    void EnableTwelveHourMode() {
    }

    void EnableMonthMode() {
    }

    void SetMax(int newMax) {
      max = newMax;
    }

    void SetValueChangedEventCallback(void*, void (*)(void*)) {
    }

  private:
    int min;
    int max;
    int value = 0;
  };
}
