#include "displayapp/screens/HeartRateDetails.h"
#include <cassert>
#include <cstring>
#include <iostream>

namespace {
  TickType_t now = 20000;

  size_t Tasks() {
    size_t count = 0;
    for (auto* t = lv_task_get_next(nullptr); t; t = lv_task_get_next(t))
      ++count;
    return count;
  }

  uint32_t FreeBytes() {
    lv_mem_monitor_t memory;
    lv_mem_monitor(&memory);
    return memory.free_size;
  }
}

TickType_t xTaskGetTickCount() {
  return now;
}

int main() {
  lv_init();
  lv_disp_drv_t driver;
  lv_disp_drv_init(&driver);
  static lv_color_t pixels[240];
  static lv_disp_buf_t buffer;
  lv_disp_buf_init(&buffer, pixels, nullptr, 240);
  driver.buffer = &buffer;
  driver.hor_res = driver.ver_res = 240;
  lv_disp_drv_register(&driver);
  using Controller = Pinetime::Controllers::HeartRateController;
  Controller hr;
  for (unsigned i = 0; i < 8; ++i)
    hr.Publish({now - 7 + i, 1024, 81, 78, 72, 81, 3}, false);
  hr.SetSchedule(Controller::Pause::Waiting, now + 100 * configTICK_RATE_HZ);
  const auto baselineTasks = Tasks();
  uint32_t restored = 0;
  uint32_t open = 0;
  for (unsigned cycle = 0; cycle < 25; ++cycle) {
    {
      Pinetime::Applications::Screens::HeartRateDetails screen(hr);
      auto* button = lv_obj_get_child(lv_scr_act(), nullptr);
      auto* body = lv_obj_get_child(lv_scr_act(), button);
      auto has = [body, button](const char* text) {
        lv_area_t labelBounds;
        lv_area_t nextBounds;
        lv_obj_get_coords(body, &labelBounds);
        lv_obj_get_coords(button, &nextBounds);
        assert(labelBounds.x1 >= 0 && labelBounds.x2 < 240 && labelBounds.y2 < nextBounds.y1);
        return std::strstr(lv_label_get_text(body), text) != nullptr;
      };
      assert(has("81 BPM") && has("Waiting"));
      assert(Tasks() == baselineTasks + 1 && !screen.OnButtonPushed());
      lv_event_send(button, LV_EVENT_SHORT_CLICKED, nullptr);
      assert(has("Median 78") && has("Range 72-81") && has("3 in 1.0s"));
      lv_event_send(button, LV_EVENT_SHORT_CLICKED, nullptr);
      assert(has("History"));
      lv_event_send(button, LV_EVENT_SHORT_CLICKED, nullptr);
      assert(has("Older history"));
      lv_event_send(button, LV_EVENT_SHORT_CLICKED, nullptr);
      now += 121 * configTICK_RATE_HZ;
      screen.Refresh();
      assert(has("Latest\n--"));
      now -= 121 * configTICK_RATE_HZ;
      open = FreeBytes();
    }
    assert(Tasks() == baselineTasks && lv_obj_get_child(lv_scr_act(), nullptr) == nullptr);
    if (cycle == 0)
      restored = FreeBytes();
    assert(FreeBytes() == restored);
  }
  std::cout << "25 open/page/expiry/back cycles; LVGL host heap delta " << restored - open << " bytes\n";
}
