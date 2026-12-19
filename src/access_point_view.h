#pragma once
#include "settings_view.h"
#include <cstring>
#include <string>

namespace AccessPointView {
// WiFi QR fields use backslash escaping, not URL encoding.
inline std::string joinCode(const char* ssid, const char* password) {
    std::string code = "WIFI:T:WPA;S:";
    auto append = [&code](const char* value) {
        for (const char* p = value; *p; ++p) {
            switch (*p) {
                case '\\': case ';': case ',': case '"': case ':': code += '\\'; break;
            }
            code += *p;
        }
    };
    append(ssid);
    code += ";P:";
    append(password);
    code += ";;";
    return code;
}

inline lv_obj_t* wifiQR(lv_obj_t* parent, const char* ssid, const char* password) {
    // The normal 33-module code renders at 5 px per module. LVGL's QR
    // canvas needs an extra four modules of white space on every side.
    constexpr lv_coord_t size = 165, margin = 20;
    auto* frame = lv_obj_create(parent);
    SettingsView::plain(frame);
    lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_size(frame, size + 2 * margin, size + 2 * margin);
    lv_obj_set_style_bg_color(frame, lv_color_white(), 0);
    auto* qr = lv_qrcode_create(frame, size, lv_color_black(), lv_color_white());
    const auto data = joinCode(ssid, password);
    if (!qr || lv_qrcode_update(qr, data.data(), data.size()) != LV_RES_OK) {
        lv_obj_del(frame);
        return nullptr;
    }
    lv_obj_center(qr);
    return frame;
}

inline void detail(lv_obj_t* parent, const char* name, const char* value, bool compact = false) {
    auto* group = lv_obj_create(parent);
    SettingsView::plain(group);
    lv_obj_set_size(group, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_clear_flag(group, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
    auto* caption = SettingsView::label(group, name, true);
    lv_obj_set_width(caption, lv_pct(100));
    auto* text = SettingsView::label(group, value);
    if (compact) lv_obj_set_style_text_font(text, &lv_font_montserrat_12, 0);
    lv_obj_set_width(text, lv_pct(100));
    lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
}

inline SettingsView::Page page(const char* ssid, const char* password, const char* ip,
                               lv_event_cb_t back, lv_event_cb_t exitAP) {
    auto result = SettingsView::page("Key and Relay Settings", back);
    const bool landscape = lv_disp_get_hor_res(nullptr) > lv_disp_get_ver_res(nullptr);
    auto* body = result.body;
    lv_obj_set_style_pad_ver(body, landscape ? 3 : 4, 0);
    lv_obj_set_flex_flow(body, landscape ? LV_FLEX_FLOW_ROW : LV_FLEX_FLOW_COLUMN);
    lv_obj_set_flex_align(body, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_column(body, 18, 0);
    if (!landscape) lv_obj_set_style_text_align(body, LV_TEXT_ALIGN_CENTER, 0);

    auto* qr = wifiQR(body, ssid, password);
    auto* info = lv_obj_create(body);
    SettingsView::plain(info);
    lv_obj_set_flex_flow(info, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_pad_row(info, landscape ? 12 : 6, 0);
    if (landscape) {
        lv_obj_set_size(info, 0, lv_pct(100));
        lv_obj_set_flex_grow(info, 1);
        lv_obj_set_scroll_dir(info, LV_DIR_VER);
        lv_obj_set_flex_align(info, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
    } else {
        lv_obj_set_size(info, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_clear_flag(info, LV_OBJ_FLAG_SCROLLABLE);
    }
    auto* prompt = SettingsView::label(landscape ? info : body, qr ? "Scan to join WiFi" : "Join WiFi manually");
    if (!landscape) lv_obj_move_to_index(prompt, 0);
    detail(info, "Network", ssid);
    detail(info, "Password", password, std::strlen(password) > 24);
    detail(info, "Open in browser", (std::string("http://") + ip).c_str());
    SettingsView::singleActionFooter(result, "Exit AP Mode", exitAP);
    return result;
}
}
