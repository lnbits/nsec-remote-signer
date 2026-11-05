#pragma once
#include <lvgl.h>

// Shared flow layouts keep controls reachable in both display orientations.
namespace Layout {
inline void column(lv_obj_t* obj, lv_coord_t gap) {
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_all(obj, 10, 0);
    lv_obj_set_style_pad_row(obj, gap, 0);
    lv_obj_set_scroll_dir(obj, LV_DIR_VER);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(obj); ++i) {
        lv_obj_t* child = lv_obj_get_child(obj, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            lv_obj_set_width(child, lv_pct(100));
            lv_label_set_long_mode(child, LV_LABEL_LONG_WRAP);
        }
    }
}

inline void row(lv_obj_t* obj, lv_coord_t height) {
    lv_obj_set_size(obj, lv_pct(100), height);
    lv_obj_set_style_pad_all(obj, 0, 0);
    lv_obj_set_style_border_width(obj, 0, 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(obj, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(obj, LV_FLEX_ALIGN_SPACE_BETWEEN, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
}

inline void wrapListRow(lv_obj_t* row) {
    lv_obj_set_height(row, LV_SIZE_CONTENT);
    lv_obj_set_scroll_dir(row, LV_DIR_VER);
    // LVGL list labels normally use a moving marquee. Wrap at the available
    // row width so timestamps and descriptions stay readable together.
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(row); ++i) {
        lv_obj_t* child = lv_obj_get_child(row, i);
        if (lv_obj_check_type(child, &lv_label_class)) {
            lv_obj_set_width(child, 0);
            lv_obj_set_flex_grow(child, 1);
            lv_label_set_long_mode(child, LV_LABEL_LONG_WRAP);
        }
    }
}

inline void fitKeyboard(lv_obj_t* form) {
    lv_obj_set_height(form, lv_pct(50));
    lv_obj_update_layout(form);
}

inline void keyboardFieldClicked(lv_event_t* e) {
    lv_obj_t* field = lv_event_get_target(e);
    fitKeyboard(lv_obj_get_parent(field));
    lv_obj_scroll_to_view(field, LV_ANIM_OFF);
}

inline void bindKeyboard(lv_obj_t* keyboard, lv_obj_t* form) {
    if (!lv_obj_has_flag(keyboard, LV_OBJ_FLAG_HIDDEN)) fitKeyboard(form);
    lv_obj_add_event_cb(keyboard, [](lv_event_t* e) {
        lv_obj_t* form = static_cast<lv_obj_t*>(lv_event_get_user_data(e));
        if (lv_obj_is_valid(form)) lv_obj_set_height(form, lv_pct(100));
    }, LV_EVENT_READY, form);
    lv_obj_add_event_cb(keyboard, [](lv_event_t* e) {
        lv_obj_t* form = static_cast<lv_obj_t*>(lv_event_get_user_data(e));
        if (lv_obj_is_valid(form)) lv_obj_set_height(form, lv_pct(100));
    }, LV_EVENT_CANCEL, form);
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(form); ++i) {
        lv_obj_t* field = lv_obj_get_child(form, i);
        if (!lv_obj_check_type(field, &lv_textarea_class)) continue;
        // Client editors create a fresh keyboard on each tap.
        lv_obj_remove_event_cb(field, keyboardFieldClicked);
        lv_obj_add_event_cb(field, keyboardFieldClicked, LV_EVENT_CLICKED, nullptr);
    }
}
}
