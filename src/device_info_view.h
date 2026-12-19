#pragma once
#include "settings_view.h"

namespace DeviceInfoView {
inline void block(lv_obj_t* body, const char* caption, const char* value, bool compact = false) {
    auto* group = lv_obj_create(body);
    SettingsView::plain(group);
    lv_obj_set_size(group, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_ver(group, 12, 0);
    lv_obj_set_style_pad_row(group, 6, 0);
    lv_obj_set_style_border_side(group, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_width(group, 1, 0);
    lv_obj_set_style_border_color(group, lv_color_hex(0x303030), 0);
    auto* label = SettingsView::label(group, caption, true);
    lv_obj_set_width(label, lv_pct(100));
    auto* text = SettingsView::label(group, value && value[0] ? value : "Not configured", compact);
    lv_obj_set_style_text_color(text, lv_color_hex(SettingsView::TEXT), 0);
    lv_obj_set_width(text, lv_pct(100));
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
}

inline SettingsView::Page page(const char* relay, const char* publicKey, const char* version,
                              const char* heap, const char* mac, const char* wifi, const char* ip,
                              lv_event_cb_t back) {
    auto result = SettingsView::page("Device Information", back);
    block(result.body, "Nostr relays", relay);
    block(result.body, "User public key", publicKey, true);
    SettingsView::row(result.body, "Software version", nullptr, version, nullptr);
    SettingsView::row(result.body, "Hardware", nullptr, "ESP32-S3 / JC3248W535", nullptr);
    SettingsView::row(result.body, "Free heap", nullptr, heap, nullptr);
    SettingsView::row(result.body, "WiFi MAC", nullptr, mac, nullptr);
    block(result.body, "WiFi", wifi);
    SettingsView::row(result.body, "IP address", nullptr, ip, nullptr);
    return result;
}
}
