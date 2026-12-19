#pragma once
#include <lvgl.h>

namespace WiFiKeyboard {
// LVGL replaces the control flags when the user switches keyboard layouts.
inline void configureKeys(lv_obj_t* keyboard) {
    auto* map = lv_btnmatrix_get_map(keyboard);
    if (lv_obj_get_user_data(keyboard) == map) return;
    lv_obj_set_user_data(keyboard, map);
    for (uint16_t i = 0; ; ++i) {
        const char* key = lv_btnmatrix_get_btn_text(keyboard, i);
        if (!key) break;
        // The stock layouts use single ASCII characters for printable keys.
        // Commit on lift so a hold or slide produces just one character.
        if (key[0] && !key[1]) {
            lv_btnmatrix_set_btn_ctrl(keyboard, i,
                LV_BTNMATRIX_CTRL_NO_REPEAT | LV_BTNMATRIX_CTRL_CLICK_TRIG);
        }
    }
}

inline void configure(lv_obj_t* keyboard) {
    configureKeys(keyboard);
    lv_obj_add_event_cb(keyboard, [](lv_event_t* event) {
        configureKeys(lv_event_get_target(event));
    }, LV_EVENT_VALUE_CHANGED, nullptr);
}
}
