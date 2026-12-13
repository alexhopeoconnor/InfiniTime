#pragma once

#include "components/heartrate/HeartRateController.h"
#include "displayapp/screens/Screen.h"

namespace Pinetime::Applications::Screens {
  class HeartRateDetails final : public Screen {
  public:
    explicit HeartRateDetails(const Controllers::HeartRateController& controller);
    ~HeartRateDetails() override;
    void Refresh() override;

  private:
    enum class Page { Latest, Window, History, Older };
    void Advance();
    const Controllers::HeartRateController& controller;
    Page page = Page::Latest;
    lv_obj_t* body;
    lv_obj_t* nextLabel;
    lv_task_t* refresh;
    char shown[160] {};
  };
}
