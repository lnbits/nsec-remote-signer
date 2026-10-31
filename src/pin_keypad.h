#pragma once
#include <lvgl.h>

namespace PinKeypad {
// Digits are entered immediately on press, once per touch. Preserve repeat for
// backspace/navigation and leave non-PIN keyboards and global input timing alone.
inline void configure(lv_obj_t* keyboard) {
    lv_keyboard_set_mode(keyboard, LV_KEYBOARD_MODE_NUMBER);
    for (uint16_t i = 0; ; ++i) {
        const char* text = lv_btnmatrix_get_btn_text(keyboard, i);
        if (!text) break;
        if (text[0] >= '0' && text[0] <= '9' && text[1] == '\0')
            lv_btnmatrix_set_btn_ctrl(keyboard, i, LV_BTNMATRIX_CTRL_NO_REPEAT);
    }
}
}
