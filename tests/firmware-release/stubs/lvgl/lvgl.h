#pragma once

#include <cstdint>
#include <cstring>

struct lv_obj_t {
  void* user_data = nullptr;
};

struct lv_objmask_mask_t {};

struct lv_draw_mask_line_param_t {};

struct lv_font_t {};

struct lv_color_t {};

struct lv_theme_t {};

struct lv_task_t {
  void* user_data = nullptr;
};

struct lv_point_t {
  int16_t x = 0;
  int16_t y = 0;
};

using lv_coord_t = int16_t;
using lv_event_t = int;
using lv_event_cb_t = void (*)(lv_obj_t*, lv_event_t);
using lv_task_cb_t = void (*)(lv_task_t*);

#define LV_ALIGN_CENTER              0
#define LV_ALIGN_IN_TOP_LEFT         1
#define LV_ALIGN_IN_TOP_RIGHT        2
#define LV_ALIGN_IN_BOTTOM_MID       3
#define LV_ALIGN_IN_BOTTOM_LEFT      4
#define LV_ALIGN_IN_BOTTOM_RIGHT     5
#define LV_ALIGN_OUT_BOTTOM_LEFT     6
#define LV_LABEL_PART_MAIN           0
#define LV_CONT_PART_MAIN            1
#define LV_LINE_PART_MAIN            2
#define LV_OBJ_PART_MAIN             3
#define LV_STATE_DEFAULT             0
#define LV_BTN_PART_MAIN             0
#define LV_RADIUS_CIRCLE             0
#define LV_LABEL_LONG_BREAK          0
#define LV_LABEL_LONG_SROLL_CIRC     1
#define LV_LAYOUT_COLUMN_LEFT        0
#define LV_FIT_NONE                  0
#define LV_EVENT_CLICKED             4
#define LV_DRAW_MASK_LINE_SIDE_LEFT  0
#define LV_DRAW_MASK_LINE_SIDE_RIGHT 1
#define LV_DISP_DEF_REFR_PERIOD      30
#define LV_TASK_PRIO_MID             3
#define LV_HOR_RES                   240
#define LV_VER_RES                   240
#define LV_EVENT_PRESSED             0
#define LV_EVENT_RELEASED            1
#define LV_EVENT_PRESS_LOST          2
#define LV_EVENT_SHORT_CLICKED       3
#define LV_COLOR_WHITE                                                                                                                     \
  lv_color_t {                                                                                                                             \
  }
#define LV_COLOR_ORANGE                                                                                                                    \
  lv_color_t {                                                                                                                             \
  }
#define LV_COLOR_GREEN                                                                                                                     \
  lv_color_t {                                                                                                                             \
  }
#define LV_COLOR_RED                                                                                                                       \
  lv_color_t {                                                                                                                             \
  }
#define LV_COLOR_BLACK                                                                                                                     \
  lv_color_t {                                                                                                                             \
  }
#define LV_COLOR_MAKE(r, g, b)                                                                                                             \
  lv_color_t {                                                                                                                             \
  }

inline lv_obj_t* lv_scr_act() {
  static lv_obj_t object {};
  return &object;
}

inline lv_obj_t* lv_obj_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline lv_obj_t* lv_btn_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline lv_obj_t* lv_label_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline lv_obj_t* lv_objmask_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline lv_objmask_mask_t* lv_objmask_add_mask(lv_obj_t*, lv_draw_mask_line_param_t*) {
  static lv_objmask_mask_t mask {};
  return &mask;
}

inline void lv_objmask_update_mask(lv_obj_t*, lv_objmask_mask_t*, lv_draw_mask_line_param_t*) {
}

inline void lv_draw_mask_line_points_init(lv_draw_mask_line_param_t*, lv_coord_t, lv_coord_t, lv_coord_t, lv_coord_t, int) {
}

inline void lv_obj_set_style_local_text_font(lv_obj_t*, uint8_t, uint8_t, const lv_font_t*) {
}

inline void lv_obj_set_style_local_text_color(lv_obj_t*, uint8_t, uint8_t, lv_color_t) {
}

inline void lv_obj_set_style_local_radius(lv_obj_t*, uint8_t, uint8_t, lv_coord_t) {
}

inline void lv_obj_set_style_local_bg_color(lv_obj_t*, uint8_t, uint8_t, lv_color_t) {
}

inline void lv_obj_set_size(lv_obj_t*, lv_coord_t, lv_coord_t) {
}

inline void lv_obj_align(lv_obj_t*, const lv_obj_t*, uint8_t, lv_coord_t, lv_coord_t) {
}

inline void lv_obj_set_event_cb(lv_obj_t* object, lv_event_cb_t callback) {
  (void) object;
  (void) callback;
}

inline void lv_label_set_text_static(lv_obj_t*, const char*) {
}

inline lv_task_t* lv_task_create(lv_task_cb_t callback, uint32_t, uint8_t, void* userData) {
  auto* task = new lv_task_t {};
  task->user_data = userData;
  (void) callback;
  return task;
}

inline void lv_task_del(lv_task_t* task) {
  delete task;
}

inline void lv_obj_clean(lv_obj_t*) {
}

inline lv_obj_t* lv_cont_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline lv_obj_t* lv_line_create(lv_obj_t*, const lv_obj_t*) {
  static lv_obj_t object {};
  return &object;
}

inline void lv_cont_set_layout(lv_obj_t*, int) {
}

inline void lv_cont_set_fit(lv_obj_t*, int) {
}

inline void lv_line_set_points(lv_obj_t*, const lv_point_t*, uint16_t) {
}

inline void lv_obj_set_pos(lv_obj_t*, lv_coord_t, lv_coord_t) {
}

inline void lv_obj_set_width(lv_obj_t*, lv_coord_t) {
}

inline void lv_obj_set_height(lv_obj_t*, lv_coord_t) {
}

inline void lv_obj_del(lv_obj_t*) {
}

inline void lv_obj_set_style_local_pad_all(lv_obj_t*, uint8_t, uint8_t, lv_coord_t) {
}

inline void lv_obj_set_style_local_pad_inner(lv_obj_t*, uint8_t, uint8_t, lv_coord_t) {
}

inline void lv_obj_set_style_local_border_width(lv_obj_t*, uint8_t, uint8_t, lv_coord_t) {
}

inline void lv_obj_set_style_local_line_width(lv_obj_t*, uint8_t, uint8_t, lv_coord_t) {
}

inline void lv_obj_set_style_local_line_color(lv_obj_t*, uint8_t, uint8_t, lv_color_t) {
}

inline void lv_obj_set_style_local_line_rounded(lv_obj_t*, uint8_t, uint8_t, bool) {
}

inline void lv_label_set_text(lv_obj_t*, const char* text) {
  static char stored[128] {};
  if (text != nullptr) {
    std::strncpy(stored, text, sizeof(stored) - 1);
    stored[sizeof(stored) - 1] = 0;
  }
}

inline void lv_label_set_text_fmt(lv_obj_t*, const char*, ...) {
}

inline char* lv_label_get_text(lv_obj_t*) {
  static char stored[128] {};
  return stored;
}

inline void lv_label_refr_text(lv_obj_t*) {
}

inline void lv_label_set_long_mode(lv_obj_t*, int) {
}
