#pragma once
#include "settings_view.h"
#include "pin_keypad.h"
#include "wifi_keyboard.h"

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
    if (cancel) SettingsView::action(footer, "Cancel", false, cancel);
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

inline Form initialPin(lv_obj_t*& first, lv_obj_t*& confirm, lv_event_cb_t save) {
    Form setup = form("Create PIN", "Save PIN", true, nullptr, save);
    auto* help = SettingsView::label(setup.page.body, "Choose at least 4 digits to protect pairing and settings.", true);
    lv_obj_set_width(help, lv_pct(100));
    lv_label_set_long_mode(help, LV_LABEL_LONG_WRAP);
    first = field(setup, "New PIN", true, 0, true);
    confirm = field(setup, "Confirm PIN", true, 0, true);
    lv_obj_add_event_cb(setup.keyboard, [](lv_event_t* event) {
        auto* keyboard = lv_event_get_target(event);
        auto* confirm = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        if (lv_keyboard_get_textarea(keyboard) != confirm) focus(keyboard, confirm);
    }, LV_EVENT_READY, confirm);
    return setup;
}

struct WiFiPassword {
    lv_obj_t* field;
    lv_obj_t* show;
};

inline WiFiPassword wifiPassword(Form& form, const char* ssid) {
    auto* network = SettingsView::label(form.page.body, ssid, true);
    lv_obj_set_width(network, lv_pct(100));
    lv_label_set_long_mode(network, LV_LABEL_LONG_WRAP);
    auto* input = field(form, "WiFi password", false, 64);
    WiFiKeyboard::configure(form.keyboard);

    // In landscape the keyboard leaves room for a single row below the field.
    const bool landscape = lv_disp_get_hor_res(nullptr) > lv_disp_get_ver_res(nullptr);
    auto* show = lv_checkbox_create(landscape ? lv_obj_get_parent(form.submit) : lv_obj_get_parent(input));
    if (landscape) lv_obj_move_to_index(show, 0);
    lv_checkbox_set_text_static(show, "Show password");
    lv_obj_clear_flag(show, LV_OBJ_FLAG_CLICK_FOCUSABLE);
    lv_obj_set_style_text_font(show, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(show, lv_color_hex(SettingsView::TEXT), 0);
    lv_obj_set_style_pad_ver(show, 10, 0);
    lv_obj_set_style_pad_column(show, 8, 0);
    lv_obj_set_style_border_color(show, lv_color_hex(SettingsView::ACCENT), LV_PART_INDICATOR);
    lv_obj_set_style_bg_color(show, lv_color_hex(SettingsView::ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    lv_obj_add_event_cb(show, [](lv_event_t* event) {
        auto* field = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        lv_textarea_set_password_mode(field, !lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED));
    }, LV_EVENT_VALUE_CHANGED, input);

    auto mask = [](lv_event_t* event) {
        auto* checkbox = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        lv_obj_clear_state(checkbox, LV_STATE_CHECKED);
        lv_event_send(checkbox, LV_EVENT_VALUE_CHANGED, nullptr);
    };
    lv_obj_add_event_cb(form.submit, mask, LV_EVENT_CLICKED, show);
    lv_obj_add_event_cb(form.keyboard, mask, LV_EVENT_READY, show);
    return {input, show};
}
}
