#pragma once
#include "settings_view.h"
#include <initializer_list>

namespace ClientDetailView {
using SettingsView::Page;
struct Detail {
    Page page;
    lv_obj_t* automatic;
    lv_obj_t* kinds;
    lv_obj_t* automaticKinds;
    lv_obj_t* keyboard;
    lv_obj_t* save;
};

inline lv_obj_t* kindsField(lv_obj_t* body, const char* title, const char* help, const char* value) {
    lv_obj_t* group = lv_obj_create(body);
    SettingsView::plain(group);
    lv_obj_set_size(group, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(group, 10, 0);
    lv_obj_set_style_pad_row(group, 6, 0);
    auto* caption = SettingsView::label(group, title);
    lv_obj_set_width(caption, lv_pct(100));
    lv_label_set_long_mode(caption, LV_LABEL_LONG_WRAP);
    auto* description = SettingsView::label(group, help, true);
    lv_obj_set_width(description, lv_pct(100));
    lv_label_set_long_mode(description, LV_LABEL_LONG_WRAP);
    auto* field = lv_textarea_create(group);
    lv_obj_set_size(field, lv_pct(100), 44);
    lv_textarea_set_one_line(field, true);
    lv_textarea_set_accepted_chars(field, "0123456789,");
    lv_textarea_set_max_length(field, 191);
    lv_textarea_set_placeholder_text(field, "e.g. 1,7,30023");
    lv_textarea_set_text(field, value);
    lv_obj_set_style_text_font(field, &lv_font_montserrat_16, 0);
    lv_obj_set_style_bg_color(field, lv_color_hex(0x262626), 0);
    lv_obj_set_style_text_color(field, lv_color_hex(SettingsView::TEXT), 0);
    lv_obj_set_style_border_color(field, lv_color_hex(0x484848), 0);
    lv_obj_set_style_border_width(field, 1, 0);
    return field;
}

inline void restoreFieldLabels(lv_obj_t* field) {
    if (!field) return;
    auto* group = lv_obj_get_parent(field);
    lv_obj_clear_flag(lv_obj_get_child(group, 0), LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(lv_obj_get_child(group, 1), LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_pad_ver(group, 10, 0);
}

inline void hideKeyboard(lv_obj_t* keyboard) {
    restoreFieldLabels(lv_keyboard_get_textarea(keyboard));
    auto* root = lv_obj_get_parent(keyboard);
    lv_label_set_text(lv_obj_get_child(lv_obj_get_child(root, 0), 1), "Client details");
    lv_obj_add_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
}

inline Detail detail(const char* key, bool automatic, const char* kinds, const char* approved,
                     lv_event_cb_t back, lv_event_cb_t save,
                     lv_event_cb_t reset, lv_event_cb_t revoke) {
    Detail result{SettingsView::page("Client details", back), nullptr, nullptr, nullptr, nullptr, nullptr};
    auto* keyCaption = SettingsView::label(result.page.body, "Public key", true);
    lv_obj_set_width(keyCaption, lv_pct(100));
    auto* identity = SettingsView::label(result.page.body, key, true);
    lv_obj_set_width(identity, lv_pct(100));
    lv_label_set_long_mode(identity, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_pad_top(identity, 6, 0);
    lv_obj_set_style_pad_bottom(identity, 10, 0);
    auto all = SettingsView::row(result.page.body, "Approve all allowed kinds", "No signing confirmation", nullptr, nullptr, 72);
    result.automatic = lv_switch_create(all.object);
    lv_obj_set_size(result.automatic, 44, 24);
    lv_obj_set_ext_click_area(result.automatic, 10);
    lv_obj_set_style_bg_color(result.automatic, lv_color_hex(SettingsView::ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (automatic) lv_obj_add_state(result.automatic, LV_STATE_CHECKED);
    result.kinds = kindsField(result.page.body, "Allowed kinds", "Empty allows all kinds.", kinds);
    result.automaticKinds = kindsField(result.page.body, "Automatically approved kinds", "Empty asks each time when the switch is off.", approved);
    if (automatic) lv_obj_add_state(result.automaticKinds, LV_STATE_DISABLED);
    lv_obj_set_style_opa(result.automaticKinds, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_add_event_cb(result.automatic, [](lv_event_t* event) {
        auto* field = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        if (lv_obj_has_state(lv_event_get_target(event), LV_STATE_CHECKED))
            lv_obj_add_state(field, LV_STATE_DISABLED);
        else lv_obj_clear_state(field, LV_STATE_DISABLED);
    }, LV_EVENT_VALUE_CHANGED, result.automaticKinds);
    SettingsView::row(result.page.body, "Reset per-kind approvals", nullptr, LV_SYMBOL_RIGHT, reset);
    auto revokeRow = SettingsView::row(result.page.body, "Revoke client", nullptr, LV_SYMBOL_RIGHT, revoke);
    lv_obj_set_style_text_color(revokeRow.text, lv_color_hex(0xff7777), 0);

    auto* footer = lv_obj_create(result.page.root);
    SettingsView::plain(footer);
    lv_obj_set_size(footer, lv_pct(100), 52);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_style_pad_column(footer, 12, 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    SettingsView::action(footer, "Cancel", false, back);
    result.save = SettingsView::action(footer, "Save", true, save);

    result.keyboard = lv_keyboard_create(result.page.root);
    lv_obj_set_size(result.keyboard, lv_pct(100), lv_pct(45));
    // Only digits, commas, deletion and Done are needed for kind lists.
    static const char* map[] = {"1", "2", "3", "4", "5", "\n",
        "6", "7", "8", "9", "0", "\n", ",", LV_SYMBOL_BACKSPACE, LV_SYMBOL_OK, ""};
    static const lv_btnmatrix_ctrl_t controls[] = {
        1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 2,
        lv_btnmatrix_ctrl_t(2 | LV_KEYBOARD_CTRL_BTN_FLAGS)
    };
    lv_keyboard_set_map(result.keyboard, LV_KEYBOARD_MODE_USER_1, map, controls);
    lv_keyboard_set_mode(result.keyboard, LV_KEYBOARD_MODE_USER_1);
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x202020), 0);
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x383838), LV_PART_ITEMS);
    lv_obj_set_style_text_color(result.keyboard, lv_color_hex(SettingsView::TEXT), LV_PART_ITEMS);
    lv_obj_add_flag(result.keyboard, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_event_cb(result.automatic, [](lv_event_t* event) {
        auto* keyboard = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        auto* field = lv_keyboard_get_textarea(keyboard);
        if (field && lv_obj_has_state(field, LV_STATE_DISABLED)) hideKeyboard(keyboard);
    }, LV_EVENT_VALUE_CHANGED, result.keyboard);
    for (auto* field : {result.kinds, result.automaticKinds}) {
        lv_obj_add_event_cb(field, [](lv_event_t* event) {
            auto* keyboard = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
            restoreFieldLabels(lv_keyboard_get_textarea(keyboard));
            auto* field = lv_event_get_target(event);
            auto* group = lv_obj_get_parent(field);
            auto* root = lv_obj_get_parent(keyboard);
            lv_label_set_text(lv_obj_get_child(lv_obj_get_child(root, 0), 1),
                lv_label_get_text(lv_obj_get_child(group, 0)));
            // The fixed header identifies the field while the keyboard is open.
            lv_obj_add_flag(lv_obj_get_child(group, 0), LV_OBJ_FLAG_HIDDEN);
            lv_obj_add_flag(lv_obj_get_child(group, 1), LV_OBJ_FLAG_HIDDEN);
            lv_obj_set_style_pad_ver(group, 4, 0);
            lv_keyboard_set_textarea(keyboard, field);
            lv_obj_clear_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
            lv_obj_update_layout(root);
            lv_obj_scroll_to_view_recursive(field, LV_ANIM_OFF);
        }, LV_EVENT_CLICKED, result.keyboard);
    }
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        hideKeyboard(lv_event_get_target(event));
    }, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        hideKeyboard(lv_event_get_target(event));
    }, LV_EVENT_CANCEL, nullptr);
    return result;
}

inline Page confirmation(const char* title, const char* message, const char* action,
                         lv_event_cb_t cancel, lv_event_cb_t confirm) {
    Page result = SettingsView::page(title, cancel);
    auto* explanation = SettingsView::label(result.body, message);
    lv_obj_set_width(explanation, lv_pct(100));
    lv_label_set_long_mode(explanation, LV_LABEL_LONG_WRAP);
    auto* footer = lv_obj_create(result.root);
    SettingsView::plain(footer);
    lv_obj_set_size(footer, lv_pct(100), 52);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_style_pad_column(footer, 12, 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    SettingsView::action(footer, "Cancel", false, cancel);
    SettingsView::action(footer, action, true, confirm);
    return result;
}
}
