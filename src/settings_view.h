#pragma once
#include <lvgl.h>

// Shared by the firmware and host layout checks; no device dependencies.
namespace SettingsView {
constexpr uint32_t BACKGROUND = 0x101010;
constexpr uint32_t TEXT = 0xffffff;
constexpr uint32_t MUTED = 0xaaaaaa;
constexpr uint32_t ACCENT = 0xdf2ccf;

struct Page { lv_obj_t* root; lv_obj_t* body; };
struct Row { lv_obj_t* object; lv_obj_t* text; lv_obj_t* detail; lv_obj_t* value; };
struct Device { Page page; lv_obj_t* wake; lv_obj_t* angle; };
struct Editor { Page page; lv_obj_t* field; lv_obj_t* keyboard; lv_obj_t* cancel; lv_obj_t* save; };

inline void plain(lv_obj_t* obj) {
    lv_obj_remove_style_all(obj);
    lv_obj_set_style_bg_color(obj, lv_color_hex(BACKGROUND), 0);
    lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(TEXT), 0);
    lv_obj_set_style_text_font(obj, &lv_font_montserrat_16, 0);
}

inline lv_obj_t* label(lv_obj_t* parent, const char* text, bool secondary = false) {
    lv_obj_t* obj = lv_label_create(parent);
    lv_label_set_text(obj, text);
    lv_obj_set_style_text_font(obj, secondary ? &lv_font_montserrat_12 : &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(obj, lv_color_hex(secondary ? MUTED : TEXT), 0);
    return obj;
}

inline Page page(const char* title, lv_event_cb_t back) {
    Page result{lv_obj_create(lv_scr_act()), nullptr};
    plain(result.root);
    lv_obj_set_size(result.root, lv_pct(100), lv_pct(100));
    lv_obj_clear_flag(result.root, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(result.root, LV_FLEX_FLOW_COLUMN);
    lv_obj_t* header = lv_obj_create(result.root);
    plain(header);
    lv_obj_set_size(header, lv_pct(100), 56);
    lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(header, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(header, 1, 0);
    lv_obj_set_style_border_color(header, lv_color_hex(0x303030), 0);
    lv_obj_t* button = lv_btn_create(header);
    plain(button);
    lv_obj_set_size(button, 44, 44);
    lv_obj_align(button, LV_ALIGN_LEFT_MID, 4, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(0x303030), LV_STATE_PRESSED);
    lv_obj_t* arrow = label(button, LV_SYMBOL_LEFT);
    lv_obj_center(arrow);
    if (back) lv_obj_add_event_cb(button, back, LV_EVENT_CLICKED, nullptr);
    lv_obj_t* heading = label(header, title);
    lv_obj_align(heading, LV_ALIGN_LEFT_MID, 56, 0);
    result.body = lv_obj_create(result.root);
    plain(result.body);
    lv_obj_set_size(result.body, lv_pct(100), 0);
    lv_obj_set_flex_grow(result.body, 1);
    lv_obj_set_flex_flow(result.body, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_hor(result.body, 12, 0);
    lv_obj_set_style_pad_ver(result.body, 8, 0);
    lv_obj_set_scroll_dir(result.body, LV_DIR_VER);
    lv_obj_set_scrollbar_mode(result.body, LV_SCROLLBAR_MODE_AUTO);
    lv_obj_set_style_bg_color(result.body, lv_color_hex(0x777777), LV_PART_SCROLLBAR);
    lv_obj_set_style_bg_opa(result.body, LV_OPA_70, LV_PART_SCROLLBAR);
    lv_obj_set_style_width(result.body, 3, LV_PART_SCROLLBAR);
    return result;
}

inline Row row(lv_obj_t* parent, const char* text, const char* detail,
               const char* value, lv_event_cb_t click, lv_coord_t height = 56) {
    Row result{lv_obj_create(parent), nullptr, nullptr, nullptr};
    plain(result.object);
    lv_obj_set_size(result.object, lv_pct(100), height);
    lv_obj_clear_flag(result.object, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_border_side(result.object, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(result.object, 1, 0);
    lv_obj_set_style_border_color(result.object, lv_color_hex(0x303030), 0);
    lv_obj_set_style_pad_column(result.object, 12, 0);
    lv_obj_set_flex_flow(result.object, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(result.object, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_t* words = lv_obj_create(result.object);
    plain(words);
    lv_obj_set_style_bg_opa(words, LV_OPA_TRANSP, 0);
    lv_obj_set_size(words, 0, LV_SIZE_CONTENT);
    lv_obj_set_flex_grow(words, 1);
    lv_obj_clear_flag(words, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_flex_flow(words, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(words, 4, 0);
    result.text = label(words, text);
    lv_obj_set_width(result.text, lv_pct(100));
    lv_label_set_long_mode(result.text, LV_LABEL_LONG_WRAP);
    if (detail) {
        result.detail = label(words, detail, true);
        lv_obj_set_width(result.detail, lv_pct(100));
        lv_label_set_long_mode(result.detail, LV_LABEL_LONG_DOT);
    }
    if (value) result.value = label(result.object, value, true);
    if (click) {
        lv_obj_add_flag(result.object, LV_OBJ_FLAG_CLICKABLE);
        lv_obj_set_style_bg_color(result.object, lv_color_hex(0x282828), LV_STATE_PRESSED);
        lv_obj_add_event_cb(result.object, click, LV_EVENT_CLICKED, nullptr);
    } else lv_obj_clear_flag(result.object, LV_OBJ_FLAG_CLICKABLE);
    return result;
}

inline Device device(bool wake, unsigned rotation, lv_event_cb_t back,
                     lv_event_cb_t toggle, lv_event_cb_t rotate,
                     lv_event_cb_t password, lv_event_cb_t pin) {
    Device result{page("Device Settings", back), nullptr, nullptr};
    Row wakeRow = row(result.page.body, "Wake screen on signing", "Signing approvals always wake.", nullptr, nullptr, 64);
    result.wake = lv_switch_create(wakeRow.object);
    lv_obj_set_size(result.wake, 44, 24);
    lv_obj_set_ext_click_area(result.wake, 10);
    lv_obj_set_style_bg_color(result.wake, lv_color_hex(ACCENT), LV_PART_INDICATOR | LV_STATE_CHECKED);
    if (wake) lv_obj_add_state(result.wake, LV_STATE_CHECKED);
    if (toggle) lv_obj_add_event_cb(result.wake, toggle, LV_EVENT_VALUE_CHANGED, nullptr);
    Row rotationRow = row(result.page.body, "Rotate display", nullptr, "", rotate);
    result.angle = rotationRow.value;
    lv_label_set_text_fmt(result.angle, "%u° " LV_SYMBOL_REFRESH, (rotation % 4) * 90);
    row(result.page.body, "AP password", nullptr, "********  " LV_SYMBOL_RIGHT, password);
    row(result.page.body, "Change PIN", nullptr, LV_SYMBOL_RIGHT, pin);
    return result;
}

struct Menu { Page page; lv_obj_t* wifiStatus; };
inline Menu menu(const char* wifiStatus, const char* apDetails,
                 lv_event_cb_t back, lv_event_cb_t device, lv_event_cb_t wifi,
                 lv_event_cb_t clients, lv_event_cb_t ap, lv_event_cb_t exitAP,
                 lv_event_cb_t info, lv_event_cb_t reboot) {
    Menu result{page("Settings", back), nullptr};
    row(result.page.body, "Device Settings", nullptr, LV_SYMBOL_RIGHT, device);
    result.wifiStatus = row(result.page.body, "WiFi Settings", wifiStatus, LV_SYMBOL_RIGHT, wifi, 64).detail;
    row(result.page.body, "Authorized Clients", nullptr, LV_SYMBOL_RIGHT, clients);
    row(result.page.body, "Key and Relay Settings", nullptr, LV_SYMBOL_RIGHT, ap);
    if (apDetails) {
        lv_obj_t* details = label(result.page.body, apDetails, true);
        lv_obj_set_width(details, lv_pct(100));
        lv_label_set_long_mode(details, LV_LABEL_LONG_WRAP);
        lv_obj_set_style_pad_ver(details, 12, 0);
        row(result.page.body, "Exit AP Mode", nullptr, LV_SYMBOL_RIGHT, exitAP);
    }
    row(result.page.body, "Device Information", nullptr, LV_SYMBOL_RIGHT, info);
    row(result.page.body, "Reboot Device", nullptr, LV_SYMBOL_RIGHT, reboot);
    return result;
}

inline lv_obj_t* action(lv_obj_t* parent, const char* text, bool primary, lv_event_cb_t callback) {
    lv_obj_t* button = lv_btn_create(parent);
    plain(button);
    lv_obj_set_size(button, 0, 44);
    lv_obj_set_flex_grow(button, 1);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? ACCENT : 0x303030), 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(primary ? 0xa02098 : 0x484848), LV_STATE_PRESSED);
    lv_obj_t* caption = label(button, text);
    lv_obj_set_style_text_color(caption, lv_color_hex(primary ? 0x000000 : TEXT), 0);
    lv_obj_center(caption);
    if (callback) lv_obj_add_event_cb(button, callback, LV_EVENT_CLICKED, nullptr);
    return button;
}

inline lv_obj_t* singleActionFooter(Page& page, const char* title, lv_event_cb_t callback) {
    auto* footer = lv_obj_create(page.root);
    plain(footer);
    lv_obj_set_size(footer, lv_pct(100), 52);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    return action(footer, title, true, callback);
}

inline Editor editor(const char* password, lv_event_cb_t cancel, lv_event_cb_t save) {
    Editor result{page("AP password", cancel), nullptr, nullptr, nullptr, nullptr};
    lv_obj_set_style_pad_row(result.page.body, 8, 0);
    result.field = lv_textarea_create(result.page.body);
    lv_textarea_set_one_line(result.field, true);
    lv_textarea_set_password_mode(result.field, true);
    lv_textarea_set_password_show_time(result.field, 0);
    lv_textarea_set_max_length(result.field, 63);
    lv_obj_set_size(result.field, lv_pct(100), 44);
    lv_obj_set_style_text_font(result.field, &lv_font_montserrat_16, 0);
    lv_textarea_set_text(result.field, password);
    lv_obj_t* help = label(result.page.body, "Used next time AP mode starts.", true);
    lv_obj_set_width(help, lv_pct(100));
    lv_label_set_long_mode(help, LV_LABEL_LONG_WRAP);
    // In landscape, reserve the space above the keyboard for the field itself.
    lv_obj_add_event_cb(result.page.body, [](lv_event_t* event) {
        auto* help = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        if (lv_obj_get_content_height(lv_event_get_target(event)) < 76)
            lv_obj_add_flag(help, LV_OBJ_FLAG_HIDDEN);
        else lv_obj_clear_flag(help, LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_SIZE_CHANGED, help);
    lv_obj_t* footer = lv_obj_create(result.page.root);
    plain(footer);
    lv_obj_set_size(footer, lv_pct(100), 52);
    lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_pad_hor(footer, 12, 0);
    lv_obj_set_style_pad_column(footer, 12, 0);
    lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    result.cancel = action(footer, "Cancel", false, cancel);
    result.save = action(footer, "Save", true, save);
    result.keyboard = lv_keyboard_create(result.page.root);
    lv_obj_set_size(result.keyboard, lv_pct(100), lv_pct(45));
    lv_keyboard_set_textarea(result.keyboard, result.field);
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x202020), 0);
    lv_obj_set_style_bg_color(result.keyboard, lv_color_hex(0x383838), LV_PART_ITEMS);
    lv_obj_set_style_text_color(result.keyboard, lv_color_hex(TEXT), LV_PART_ITEMS);
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        lv_obj_add_flag(lv_event_get_target(event), LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_READY, nullptr);
    lv_obj_add_event_cb(result.keyboard, [](lv_event_t* event) {
        lv_obj_add_flag(lv_event_get_target(event), LV_OBJ_FLAG_HIDDEN);
    }, LV_EVENT_CANCEL, nullptr);
    lv_obj_add_event_cb(result.field, [](lv_event_t* event) {
        auto* keyboard = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
        lv_obj_clear_flag(keyboard, LV_OBJ_FLAG_HIDDEN);
        lv_obj_update_layout(lv_obj_get_parent(keyboard));
        lv_obj_scroll_to_view(lv_event_get_target(event), LV_ANIM_OFF);
    }, LV_EVENT_CLICKED, result.keyboard);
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
