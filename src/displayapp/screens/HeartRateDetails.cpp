#include "displayapp/screens/HeartRateDetails.h"
#include "displayapp/InfiniTimeTheme.h"
#include <task.h>
#include <cstdio>
#include <cstring>

using namespace Pinetime::Applications::Screens;
using Controller = Pinetime::Controllers::HeartRateController;

namespace {
  void Describe(const Controller::Reading& data, TickType_t now, char (&text)[48]) {
    using State = Controller::States;
    if (data.pause == Controller::Pause::Docked || data.pause == Controller::Pause::Off) {
      (void) std::snprintf(text, sizeof(text), "%s", data.pause == Controller::Pause::Docked ? "Docked" : "Off");
      return;
    }
    const char* failure = nullptr;
    switch (data.state) {
      case State::NoTouch:
        failure = "No contact";
        break;
      case State::SignalUnstable:
        failure = "Unstable signal";
        break;
      case State::AmbientLight:
        failure = "Ambient light";
        break;
      case State::SensorError:
        failure = "Sensor error";
        break;
      default:
        break;
    }
    if (data.pause == Controller::Pause::Waiting) {
      const auto delta = data.nextTick - now;
      const auto seconds =
        static_cast<int32_t>(delta) <= 0 ? 0UL : static_cast<unsigned long>((delta + configTICK_RATE_HZ - 1) / configTICK_RATE_HZ);
      (void) std::snprintf(text, sizeof(text), "%s\nNext in %lus", failure != nullptr ? failure : "Waiting", seconds);
    } else {
      (void) std::snprintf(text, sizeof(text), "%s", failure != nullptr ? failure : "Measuring");
    }
  }
}

HeartRateDetails::HeartRateDetails(const Controllers::HeartRateController& controller) : controller {controller} {
  body = lv_label_create(lv_scr_act(), nullptr);
  lv_obj_set_style_local_text_font(body, LV_LABEL_PART_MAIN, LV_STATE_DEFAULT, &jetbrains_mono_bold_20);
  lv_obj_align(body, nullptr, LV_ALIGN_IN_TOP_LEFT, 8, 5);
  auto* next = lv_btn_create(lv_scr_act(), nullptr);
  lv_obj_set_size(next, 224, 44);
  lv_obj_align(next, nullptr, LV_ALIGN_IN_BOTTOM_MID, 0, -4);
  next->user_data = this;
  lv_obj_set_event_cb(next, [](lv_obj_t* obj, lv_event_t event) {
    if (event == LV_EVENT_SHORT_CLICKED) {
      static_cast<HeartRateDetails*>(obj->user_data)->Advance();
    }
  });
  nextLabel = lv_label_create(next, nullptr);
  lv_label_set_text_static(nextLabel, "Window >");
  Refresh();
  refresh = lv_task_create(RefreshTaskCallback, 500, LV_TASK_PRIO_MID, this);
}

HeartRateDetails::~HeartRateDetails() {
  lv_task_del(refresh);
  lv_obj_clean(lv_scr_act());
}

void HeartRateDetails::Advance() {
  switch (page) {
    case Page::Latest:
      page = Page::Window;
      break;
    case Page::Window:
      page = Page::History;
      break;
    case Page::History:
      page = controller.Snapshot().historyCount > 4 ? Page::Older : Page::Latest;
      break;
    case Page::Older:
      page = Page::Latest;
      break;
  }
  Refresh();
}

void HeartRateDetails::Refresh() {
  const auto data = controller.Snapshot();
  const auto now = xTaskGetTickCount();
  char text[sizeof(shown)] {};
  const char* next = nullptr;
  const auto& sample = data.latest;
  const auto age = static_cast<unsigned long>(data.LastValidHeartRateAgeSeconds(now));
  char state[48] {};
  Describe(data, now, state);
  const bool available = data.GetReadingStatus(now) != Controller::ReadingStatus::Unavailable;
  if (page == Page::Latest) {
    next = "Window >";
    if (available) {
      (void) std::snprintf(text, sizeof(text), "Latest\n%u BPM\n%lus ago\n\n%s", sample.latest, age, state);
    } else {
      (void) std::snprintf(text, sizeof(text), "Latest\n--\n\n%s", state);
    }
  } else if (page == Page::Window) {
    next = "History >";
    if (available && sample.count == 3) {
      const auto tenths = static_cast<unsigned long>((sample.spanTicks * 10U + configTICK_RATE_HZ / 2) / configTICK_RATE_HZ);
      (void) std::snprintf(text,
                           sizeof(text),
                           "Window\nMedian %u BPM\nRange %u-%u\n3 in %lu.%lus\n%lus ago",
                           sample.median,
                           sample.minimum,
                           sample.maximum,
                           tenths / 10,
                           tenths % 10,
                           age);
    } else {
      (void) std::snprintf(text, sizeof(text), "Window\nNo current window\n\n%s", state);
    }
  } else {
    const unsigned first = page == Page::Older ? 4 : 0;
    next = first == 0 && data.historyCount > 4 ? "Older >" : "Latest >";
    size_t used = std::snprintf(text, sizeof(text), "%s", first == 0 ? "History" : "Older history");
    if (data.historyCount == 0) {
      (void) std::snprintf(&text[used], sizeof(text) - used, "\nNo readings yet");
    }
    for (unsigned i = first; i < data.historyCount && i < first + 4; ++i) {
      const auto& entry = data.history[i];
      const auto secs = static_cast<unsigned long>((now - entry.tick) / configTICK_RATE_HZ);
      const auto written = std::snprintf(&text[used],
                                         sizeof(text) - used,
                                         "\n%3u BPM  %lu%s ago",
                                         entry.latest,
                                         secs < 60 ? secs : secs / 60,
                                         secs < 60 ? "s" : "m");
      if (written < 0 || static_cast<size_t>(written) >= sizeof(text) - used) {
        break;
      }
      used += static_cast<size_t>(written);
    }
  }
  if (std::strcmp(shown, text) != 0) {
    std::memcpy(shown, text, sizeof(shown));
    lv_label_set_text_static(body, shown);
  }
  if (std::strcmp(lv_label_get_text(nextLabel), next) != 0) {
    lv_label_set_text_static(nextLabel, next);
  }
}
