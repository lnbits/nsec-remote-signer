#pragma once
#include "settings_view.h"
#include <string>

namespace ClientsListView {
inline SettingsView::Row clientRow(lv_obj_t* body, const char* name, const char* key,
                                   const char* connected, const char* status) {
    std::string primary = name[0] ? name : std::string(key).substr(0, 16) + "...";
    std::string detail = std::string(connected) + "\n";
    if (name[0]) detail += std::string(key).substr(0, 8) + "... / ";
    detail += status;
    auto row = SettingsView::row(body, primary.c_str(), detail.c_str(), LV_SYMBOL_RIGHT, nullptr, 64);
    lv_label_set_long_mode(row.text, LV_LABEL_LONG_DOT);
    lv_obj_set_height(row.text, 19);
    return row;
}

inline unsigned pageSize(unsigned count) {
    int height = lv_disp_get_ver_res(nullptr) - 56 - 16;
    unsigned withoutFooter = height > 0 ? unsigned(height / 64) : 1;
    if (count <= withoutFooter) return withoutFooter ? withoutFooter : 1;
    unsigned withFooter = height > 52 ? unsigned((height - 52) / 64) : 1;
    return withFooter ? withFooter : 1;
}
struct List { SettingsView::Page page; unsigned index; unsigned begin; unsigned end; };
inline List page(unsigned count, unsigned requestedPage, lv_event_cb_t back,
                 lv_event_cb_t previous, lv_event_cb_t next) {
    unsigned size = pageSize(count);
    unsigned pages = count ? (count + size - 1) / size : 1;
    unsigned index = requestedPage < pages ? requestedPage : pages - 1;
    unsigned end = (index + 1) * size;
    if (end > count) end = count;
    List result{SettingsView::page("Authorized Clients", back), index, index * size, end};
    if (!count) {
        auto* empty = SettingsView::label(result.page.body, "No authorized clients. Pair a client to add one.", true);
        lv_obj_set_width(empty, lv_pct(100));
        lv_label_set_long_mode(empty, LV_LABEL_LONG_WRAP);
    }
    if (pages > 1) {
        auto* footer = lv_obj_create(result.page.root);
        SettingsView::plain(footer);
        lv_obj_set_size(footer, lv_pct(100), 52);
        lv_obj_clear_flag(footer, LV_OBJ_FLAG_SCROLLABLE);
        lv_obj_set_style_pad_hor(footer, 12, 0);
        lv_obj_set_style_pad_column(footer, 12, 0);
        lv_obj_set_flex_flow(footer, LV_FLEX_FLOW_ROW);
        lv_obj_set_flex_align(footer, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
        auto* prev = SettingsView::action(footer, "Previous", false, previous);
        lv_obj_set_style_opa(prev, LV_OPA_50, LV_STATE_DISABLED);
        if (!index) lv_obj_add_state(prev, LV_STATE_DISABLED);
        auto* counter = SettingsView::label(footer, "", true);
        lv_label_set_text_fmt(counter, "%u / %u", index + 1, pages);
        auto* following = SettingsView::action(footer, "Next", false, next);
        lv_obj_set_style_opa(following, LV_OPA_50, LV_STATE_DISABLED);
        if (index + 1 == pages) lv_obj_add_state(following, LV_STATE_DISABLED);
    }
    return result;
}
}
