#pragma once
#include <lvgl.h>
#include <cstring>

namespace UIUpdates {
// Compare the actual widget, not a cached pointer: screens recreate their labels.
inline void statusLabel(lv_obj_t* label, const char* text, uint32_t rgb) {
    if (!label || !lv_obj_is_valid(label)) return;
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
    lv_color_t color = lv_color_hex(rgb);
    if (lv_obj_get_style_text_color(label, LV_PART_MAIN).full != color.full)
        lv_obj_set_style_text_color(label, color, LV_PART_MAIN);
}
}
