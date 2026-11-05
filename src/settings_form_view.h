#pragma once
#include "settings_view.h"
#include "pin_keypad.h"

namespace SettingsFormView {
struct Form {
    SettingsView::Page page;
    lv_obj_t* keyboard;
    lv_obj_t* status;
    lv_obj_t* submit;
};

inline void restoreLabel(lv_obj_t* field) {
    if (!field) return;
    auto* group = lv_obj_get_parent(field);
    lv_obj_clear_flag(lv_obj_get_child(group, 0), LV_OBJ_FLAG_HIDDEN);
    bool compact = lv_obj_get_user_data(group) != nullptr;
    lv_obj_set_height(group, compact ? 64 : LV_SIZE_CONTENT);
    lv_obj_set_style_pad_ver(group, compact ? 0 : 8, 0);
}
inline void hideKeyboard(lv_obj_t* keyboard) {
    restoreLabel(lv_keyboard_get_textarea(keyboard));
    auto* root = lv_obj_get_parent(keyboard);
    auto* title = static_cast<const char*>(lv_obj_get_user_data(root));
    lv_label_set_text(lv_obj_get_child(lv_obj_get_child(root, 0), 1), title);
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}
inline void focus(lv_obj_t* keyboard, lv_obj_t* field) {
    restoreLabel(lv_keyboard_get_textarea(keyboard));
    auto* group = lv_obj_get_parent(field);
    auto* root = lv_obj_get_parent(keyboard);
    auto* caption = lv_obj_get_child(group, 0);
    lv_label_set_text(lv_obj_get_child(lv_obj_get_child(root, 0), 1), lv_label_get_text(caption));
    lv_obj_add_flag(caption, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_ver(group, 4, 0);
    if (lv_obj_get_user_data(group)) lv_obj_set_height(group, 52);
    lv_keyboard_set_textarea(keyboard, field);
    lv_obj_clear_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_update_layout(root);
    lv_obj_scroll_to_view_recursive(field, LV_ANIM_OFF);
}
inline Form form(const char* title, const char* submitText, bool numeric,
                 lv_event_cb_t cancel, lv_event_cb_t submit) {
    Form result{SettingsView::page(title, cancel), nullptr, nullptr, nullptr};
    lv_obj_set_user_data(result.page.root, const_cast<char*>(title));
    result.status = SettingsView::label(result.page.body, "", true);
    lv_obj_set_width(result.status, lv_pct(100));
    lv_label_set_long_mode(result.status, LV_LABEL_LONG_WRAP);
    lv_obj_add_flag(result.status, LV_OBJ_FLAG_HIDDEN);
    auto* footer = lv_obj_create(result.page.root);
    SettingsView::plain(footer);
    lv_obj_set_size(footer, lv_pct(100), 52);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_style_pad_column(footer, 12, 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    SettingsView::action(footer, "Cancel", false, cancel);
    result.submit = SettingsView::action(footer, submitText, true, submit);
    result.keyboard = lv_keyboard_create(result.page.root);
    lv_obj_set_size(result.keyboard, lv_pct(100), lv_pct(45));
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x202020), 0);
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x383838), LV_PART_ITEMS);
    lv_obj_set_style_text_color(result.keyboard, lv_color_hex(SettingsView::TEXT), LV_PART_ITEMS);
    if (numeric) PinKeypad::configure(result.keyboard);
    lv_obj_add_flag(result.keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        hideKeyboard(lv_event_get_target(event));
    }, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        hideKeyboard(lv_event_get_target(event));
    }, LV_EVENT_CANCEL, nullptr);
    return result;
}

inline lv_obj_t* field(Form& form, const char* caption, bool pin = false, uint32_t maxLength = 0, bool compact = false) {
    auto* group = lv_obj_create(form.page.body);
    SettingsView::plain(group);
    lv_obj_set_size(group, lv_pct(100), compact ? 64 : LV_SIZE_CONTENT);
    lv_obj_set_user_data(group, compact ? (void*)1 : nullptr);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_ver(group, 8, 0);
    lv_obj_set_style_pad_row(group, 6, 0);
    lv_obj_set_flex_flow(group, compact ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    if (compact) {
        lv_obj_set_style_pad_ver(group, 0, 0);
        lv_obj_set_style_pad_column(group, 12, 0);
        lv_obj_set_flex_align(group, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    }
    auto* label = SettingsView::label(group, caption);
    lv_obj_set_width(label, lv_pct(compact ? 40 : 100));
    lv_label_set_long_mode(label, LV_LABEL_LONG_WRAP);
    auto* input = lv_textarea_create(group);
    lv_textarea_set_one_line(input, true);
    lv_textarea_set_password_mode(input, true);
    lv_textarea_set_password_show_time(input, 0);
    if (pin) lv_textarea_set_accepted_chars(input, "0123456789");
    if (maxLength) lv_textarea_set_max_length(input, maxLength);
    lv_obj_set_size(input, compact ? 0 : lv_pct(100), 44);
    if (compact) lv_obj_set_flex_grow(input, 1);
    lv_obj_set_style_text_font(input, &lv_font_montserrat_16, 0);
    lv_obj_set_style_bg_color(input, lv_color_hex(0x262626), 0);
    lv_obj_set_style_text_color(input, lv_color_hex(SettingsView::TEXT), 0);
    lv_obj_set_style_border_color(input, lv_color_hex(0x484848), 0);
    lv_obj_set_style_border_width(input, 1, 0);
    lv_obj_add_event_cb(input, [](lv_event_t* event) {
        focus(static_cast<lv_obj_t*>(lv_event_get_user_data(event)), lv_event_get_target(event));
    }, LV_EVENT_CLICKED, form.keyboard);
    return input;
}
}
