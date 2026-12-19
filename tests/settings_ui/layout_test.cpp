#include "settings_view.h"
#include "access_point_view.h"
#include "settings_form_view.h"
#include "clients_list_view.h"
#include "client_detail_view.h"
#include "device_info_view.h"
#include "settings_actions.h"
#include <Preferences.h>
#include <cassert>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

static int width = 480, height = 320;
static std::vector<lv_color_t> pixels;
static lv_disp_drv_t driver;
static lv_disp_t* display;
static int actions = 0;
static void click(lv_event_t*) { ++actions; }
static void flush(lv_disp_drv_t* drv, const lv_area_t* area, lv_color_t* colors) {
    for (int y = area->y1; y <= area->y2; ++y)
        for (int x = area->x1; x <= area->x2; ++x)
            pixels[y * width + x] = *colors++;
    lv_disp_flush_ready(drv);
}
static void size(int w, int h) {
    width = w; height = h;
    pixels.resize(w * h);
    driver.hor_res = w; driver.ver_res = h;
    lv_disp_drv_update(display, &driver);
    lv_obj_update_layout(lv_scr_act());
}
static void inside(lv_obj_t* obj, lv_obj_t* parent) {
    lv_area_t child, outer;
    lv_obj_get_coords(obj, &child);
    lv_obj_get_coords(parent, &outer);
    assert(child.x1 >= outer.x1 && child.y1 >= outer.y1);
    if (!(child.x2 <= outer.x2 && child.y2 <= outer.y2)) {
        std::fprintf(stderr,"Overflow child %d,%d-%d,%d parent %d,%d-%d,%d label=%s\n",
            child.x1,child.y1,child.x2,child.y2,outer.x1,outer.y1,outer.x2,outer.y2,
            lv_obj_check_type(obj,&lv_label_class) ? lv_label_get_text(obj) : "(object)");
    }
    assert(child.x2 <= outer.x2 && child.y2 <= outer.y2);
}
static void textFits(lv_obj_t* obj) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return;
    if (lv_obj_check_type(obj, &lv_label_class)) {
        lv_point_t natural;
        lv_txt_get_size(&natural, lv_label_get_text(obj), lv_obj_get_style_text_font(obj, LV_PART_MAIN),
            0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        // Secondary status text deliberately uses ellipsis; primary text must fit.
        if (lv_label_get_long_mode(obj) == LV_LABEL_LONG_WRAP) {
            lv_txt_get_size(&natural, lv_label_get_text(obj), lv_obj_get_style_text_font(obj, LV_PART_MAIN),
                0, 0, lv_obj_get_width(obj), LV_TEXT_FLAG_NONE);
            assert(natural.y <= lv_obj_get_content_height(obj));
        } else if (lv_label_get_long_mode(obj) != LV_LABEL_LONG_DOT)
            assert(natural.x <= lv_obj_get_width(obj));
        if (!lv_obj_has_flag(lv_obj_get_parent(obj), LV_OBJ_FLAG_SCROLLABLE))
            inside(obj, lv_obj_get_parent(obj));
    }
    for (uint32_t i = 0; i < lv_obj_get_child_cnt(obj); ++i) textFits(lv_obj_get_child(obj, i));
}
static void render(const std::filesystem::path& dir, const char* name) {
    lv_tick_inc(300);
    lv_timer_handler();
    lv_obj_update_layout(lv_scr_act());
    lv_obj_invalidate(lv_scr_act());
    lv_refr_now(display);
    std::ofstream out(dir / (std::string(name) + ".ppm"), std::ios::binary);
    out << "P6\n" << width << " " << height << "\n255\n";
    for (auto pixel : pixels) {
        lv_color32_t value; value.full = lv_color_to32(pixel);
        char rgb[] = {char(value.ch.red), char(value.ch.green), char(value.ch.blue)};
        out.write(rgb, 3);
    }
}
int main(int argc, char** argv) {
    assert(argc == 2);
    std::filesystem::path dir(argv[1]);
    std::filesystem::create_directories(dir);
    lv_init();
    static lv_color_t buffer[480 * 20];
    static lv_disp_draw_buf_t draw;
    lv_disp_draw_buf_init(&draw, buffer, nullptr, 480 * 20);
    lv_disp_drv_init(&driver);
    driver.hor_res = width; driver.ver_res = height;
    driver.draw_buf = &draw; driver.flush_cb = flush;
    pixels.resize(width * height);
    display = lv_disp_drv_register(&driver);
    // Rotate the same live page through all four orientations.
    auto device = SettingsView::device(true, 0, click, click, click, click, click);
    for (int rotation = 0; rotation < 4; ++rotation) {
        size(rotation % 2 ? 320 : 480, rotation % 2 ? 480 : 320);
        lv_label_set_text_fmt(device.angle, "%u° " LV_SYMBOL_REFRESH, unsigned(rotation * 90));
        lv_obj_update_layout(device.page.root);
        inside(lv_obj_get_child(device.page.root, 0), device.page.root);
        assert(lv_obj_get_height(lv_obj_get_child(device.page.root, 0)) == 56);
        assert(lv_obj_get_scroll_bottom(device.page.body) <= 0);
        for (uint32_t i = 0; i < 4; ++i)
            inside(lv_obj_get_child(device.page.body, i), device.page.body);
        textFits(device.page.root);
        render(dir, ("device-" + std::to_string(rotation)).c_str());
    }
    lv_event_send(device.wake, LV_EVENT_VALUE_CHANGED, nullptr);
    assert(actions == 1);
    lv_event_send(lv_obj_get_child(device.page.body, 1), LV_EVENT_CLICKED, nullptr);
    assert(actions == 2);
    // Exercise the same switch save/rollback path used by the firmware callback.
    assert(SettingsActions::saveWakeSwitch(device.wake));
    assert(Settings::getWakeScreenOnSigning());
    lv_obj_clear_state(device.wake, LV_STATE_CHECKED);
    assert(SettingsActions::saveWakeSwitch(device.wake));
    assert(!Settings::getWakeScreenOnSigning());
    for (bool opening : {false, true}) {
        Preferences::failOpen = opening;
        Preferences::failWrite = !opening;
        lv_obj_add_state(device.wake, LV_STATE_CHECKED);
        assert(!SettingsActions::saveWakeSwitch(device.wake));
        assert(!lv_obj_has_state(device.wake, LV_STATE_CHECKED));
        assert(!Settings::getWakeScreenOnSigning());
    }
    Preferences::failOpen = Preferences::failWrite = false;
    lv_obj_clean(lv_scr_act());
    assert(AccessPointView::joinCode("Remote-Signer-Portal", "ABCDEFGH23456789") ==
           "WIFI:T:WPA;S:Remote-Signer-Portal;P:ABCDEFGH23456789;;");
    assert(AccessPointView::joinCode(R"(A;B\C)", R"(a,b:c"d;e\f)") ==
           R"(WIFI:T:WPA;S:A\;B\\C;P:a\,b\:c\"d\;e\\f;;)");
    for (bool portrait : {false, true}) {
        size(portrait ? 320 : 480, portrait ? 480 : 320);
        for (bool ap : {false, true}) {
            auto menu = SettingsView::menu("A-very-long-WiFi-network-name-12345", ap,
                click, click, click, click, click, click, click, click);
            lv_obj_update_layout(menu.page.root);
            textFits(menu.page.root);
            std::string name = std::string("menu-") + (portrait ? "portrait" : "landscape") + (ap ? "-ap" : "");
            render(dir, name.c_str());
            lv_obj_t* header = lv_obj_get_child(menu.page.root, 0);
            lv_area_t before, after;
            lv_obj_get_coords(header, &before);
            lv_obj_scroll_to_y(menu.page.body, 1000, LV_ANIM_OFF);
            lv_obj_get_coords(header, &after);
            assert(before.y1 == after.y1 && after.y2 == 55);
            render(dir, (name + "-scrolled").c_str());
            lv_obj_clean(lv_scr_act());
        }
        for (const auto& password : {std::string("ABCDEFGH23456789"), std::string(R"(a,b:c"d;e\f)"),
                                     std::string(63, 'W'), std::string(63, ';')}) {
            auto ap = AccessPointView::page("Remote-Signer-Portal", password.c_str(), "192.168.4.1", click, click);
            lv_obj_update_layout(ap.root);
            textFits(ap.root);
            auto* frame = lv_obj_get_child(ap.body, portrait ? 1 : 0);
            auto* qr = lv_obj_get_child(frame, 0);
            assert(lv_obj_check_type(qr, &lv_qrcode_class));
            inside(frame, ap.body);
            inside(qr, frame);
            assert(lv_obj_get_width(frame) - lv_obj_get_width(qr) >= 40);
            auto* info = lv_obj_get_child(ap.body, portrait ? 2 : 1);
            auto* prompt = lv_obj_get_child(portrait ? ap.body : info, 0);
            inside(prompt, ap.body);
            inside(info, ap.body);
            inside(lv_obj_get_child(info, -1), ap.body);
            assert(lv_obj_get_scroll_bottom(ap.body) <= 0);
            assert(lv_obj_get_scroll_bottom(info) <= 0);
            auto* footer = lv_obj_get_child(ap.root, 2);
            inside(footer, ap.root);
            auto suffix = password.front() == 'A' ? "" : password.front() == 'W' ? "-long" :
                          password.front() == ';' ? "-escaped" : "-special";
            render(dir, (std::string("ap-qr-") + (portrait ? "portrait" : "landscape") + suffix).c_str());
            int before = actions;
            lv_event_send(lv_obj_get_child(lv_obj_get_child(ap.root, 0), 0), LV_EVENT_CLICKED, nullptr);
            assert(actions == before + 1);
            lv_event_send(lv_obj_get_child(footer, 0), LV_EVENT_CLICKED, nullptr);
            assert(actions == before + 2);
            lv_obj_clean(lv_scr_act());
        }
        const int beforeEditor = actions;
        auto editor = SettingsView::editor("example-password", click, click);
        lv_obj_update_layout(editor.page.root);
        inside(editor.field, editor.page.body);
        inside(editor.keyboard, editor.page.root);
        inside(editor.save, lv_obj_get_parent(editor.save));
        assert(lv_obj_get_y(lv_obj_get_parent(editor.save)) + 52 <= lv_obj_get_y(editor.keyboard));
        assert(lv_textarea_get_password_mode(editor.field));
        lv_obj_t* help = lv_obj_get_child(editor.page.body, 1);
        assert(lv_obj_has_flag(help, LV_OBJ_FLAG_HIDDEN) == !portrait);
        std::string name = std::string("editor-") + (portrait ? "portrait" : "landscape");
        render(dir, name.c_str());
        lv_event_send(editor.keyboard, LV_EVENT_READY, nullptr);
        assert(lv_obj_has_flag(editor.keyboard, LV_OBJ_FLAG_HIDDEN));
        assert(actions == beforeEditor); // Keyboard Done must not invoke Save.
        render(dir, (name + "-done").c_str());
        lv_event_send(editor.field, LV_EVENT_CLICKED, nullptr);
        assert(!lv_obj_has_flag(editor.keyboard, LV_OBJ_FLAG_HIDDEN));
        lv_event_send(editor.keyboard, LV_EVENT_CANCEL, nullptr);
        assert(lv_obj_has_flag(editor.keyboard, LV_OBJ_FLAG_HIDDEN));
        // Drafts and keyboard dismissal must not write the saved password.
        String previous = Settings::getAPPassword();
        lv_textarea_set_text(editor.field, "unsaved-draft");
        lv_event_send(editor.keyboard, LV_EVENT_READY, nullptr);
        assert(Settings::getAPPassword() == previous);
        lv_event_send(editor.cancel, LV_EVENT_CLICKED, nullptr);
        assert(Settings::getAPPassword() == previous);
        assert(actions == beforeEditor + 1); // Cancel only navigates.
        lv_textarea_set_text(editor.field, "short");
        assert(SettingsActions::savePasswordDraft(editor.field) == SettingsActions::PasswordSave::Invalid);
        lv_textarea_set_text(editor.field, "updated-password");
        Preferences::failWrite = true;
        assert(SettingsActions::savePasswordDraft(editor.field) == SettingsActions::PasswordSave::Failed);
        assert(Settings::getAPPassword() == previous);
        Preferences::failWrite = false;
        assert(SettingsActions::savePasswordDraft(editor.field) == SettingsActions::PasswordSave::Saved);
        assert(Settings::getAPPassword() == "updated-password");
        assert(!Settings::getWakeScreenOnSigning());
        lv_obj_clean(lv_scr_act());
    }
    for (bool portrait : {false, true}) {
        size(portrait ? 320 : 480, portrait ? 480 : 320);
        const char* key = "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
        const std::string orientation = portrait ? "portrait" : "landscape";
        auto detail = ClientDetailView::detail(key, false, "1,7,30023", "7", click, click, click, click,
            "Example client", "Connected 2026-11-05 00:00 UTC");
        lv_obj_update_layout(detail.page.root);
        textFits(detail.page.root);
        inside(detail.save, lv_obj_get_parent(detail.save));
        assert(lv_obj_get_height(lv_obj_get_child(detail.page.root, 0)) == 56);
        render(dir, ("client-" + orientation).c_str());
        assert(std::string(lv_textarea_get_text(detail.name)) == "Example client");
        lv_event_send(detail.name, LV_EVENT_CLICKED, nullptr);
        lv_obj_update_layout(detail.page.root);
        assert(lv_keyboard_get_mode(detail.keyboard) == LV_KEYBOARD_MODE_TEXT_LOWER);
        inside(detail.name, detail.page.body);
        lv_textarea_set_text(detail.name, "My renamed client");
        render(dir, ("client-name-" + orientation + "-keyboard").c_str());
        int beforeNameDone = actions;
        lv_event_send(detail.keyboard, LV_EVENT_READY, nullptr);
        assert(actions == beforeNameDone); // Done preserves the draft; Save is explicit.
        assert(std::string(lv_textarea_get_text(detail.name)) == "My renamed client");
        // Opening the same field twice reuses a single keyboard.
        auto* root = detail.page.root;
        const uint32_t count = lv_obj_get_child_cnt(root);
        lv_event_send(detail.kinds, LV_EVENT_CLICKED, nullptr);
        lv_event_send(detail.kinds, LV_EVENT_CLICKED, nullptr);
        lv_obj_update_layout(root);
        assert(lv_obj_get_child_cnt(root) == count);
        assert(lv_keyboard_get_textarea(detail.keyboard) == detail.kinds);
        assert(lv_keyboard_get_mode(detail.keyboard) == LV_KEYBOARD_MODE_USER_1);
        inside(detail.kinds, detail.page.body);
        assert(lv_obj_get_y(lv_obj_get_parent(detail.save)) + 52 <= lv_obj_get_y(detail.keyboard));
        // The keyboard must support commas as well as digits.
        lv_textarea_set_text(detail.kinds, "");
        lv_btnmatrix_set_selected_btn(detail.keyboard, 0);
        lv_event_send(detail.keyboard, LV_EVENT_VALUE_CHANGED, nullptr);
        lv_btnmatrix_set_selected_btn(detail.keyboard, 10);
        lv_event_send(detail.keyboard, LV_EVENT_VALUE_CHANGED, nullptr);
        lv_btnmatrix_set_selected_btn(detail.keyboard, 1);
        lv_event_send(detail.keyboard, LV_EVENT_VALUE_CHANGED, nullptr);
        assert(std::string(lv_textarea_get_text(detail.kinds)) == "1,2");
        render(dir, ("client-" + orientation + "-keyboard").c_str());
        const int beforeDone = actions;
        lv_event_send(detail.keyboard, LV_EVENT_READY, nullptr);
        assert(lv_obj_has_flag(detail.keyboard, LV_OBJ_FLAG_HIDDEN));
        assert(actions == beforeDone);
        lv_event_send(detail.automaticKinds, LV_EVENT_CLICKED, nullptr);
        lv_obj_update_layout(root);
        assert(lv_keyboard_get_textarea(detail.keyboard) == detail.automaticKinds);
        inside(detail.automaticKinds, detail.page.body);
        lv_obj_add_state(detail.automatic, LV_STATE_CHECKED);
        lv_event_send(detail.automatic, LV_EVENT_VALUE_CHANGED, nullptr);
        assert(lv_obj_has_state(detail.automaticKinds, LV_STATE_DISABLED));
        assert(lv_obj_has_flag(detail.keyboard, LV_OBJ_FLAG_HIDDEN));
        assert(std::string(lv_textarea_get_text(detail.automaticKinds)) == "7");
        lv_obj_clear_state(detail.automatic, LV_STATE_CHECKED);
        lv_event_send(detail.automatic, LV_EVENT_VALUE_CHANGED, nullptr);
        assert(!lv_obj_has_state(detail.automaticKinds, LV_STATE_DISABLED));
        lv_obj_scroll_to_y(detail.page.body, 1000, LV_ANIM_OFF);
        render(dir, ("client-" + orientation + "-scrolled").c_str());
        lv_obj_clean(lv_scr_act());
        auto confirm = SettingsView::confirmation("Revoke client",
            "Remove this client's authorization? It will need approval to connect again.", "Revoke", click, click);
        lv_obj_update_layout(confirm.root);
        textFits(confirm.root);
        render(dir, ("client-confirm-" + orientation).c_str());
        lv_obj_clean(lv_scr_act());
        auto info = DeviceInfoView::page("wss://relay.example.com/a/long/path/that/must/wrap/in/portrait",
            key, "v1.1.3", "186432 bytes", "28:84:85:49:70:44",
            "A-very-long-WiFi-network-name-12345", "192.168.100.123", click);
        lv_obj_update_layout(info.root);
        textFits(info.root);
        render(dir, ("info-" + orientation).c_str());
        lv_obj_scroll_to_y(info.body, 1000, LV_ANIM_OFF);
        render(dir, ("info-" + orientation + "-scrolled").c_str());
        assert(lv_obj_get_y(lv_obj_get_child(info.root, 0)) == 0);
        lv_obj_clean(lv_scr_act());
        // A pressed row must not have a separate opaque rectangle behind its words.
        auto menu = SettingsView::menu("Connected", false, click, click, click, click, click, click, click, click);
        auto* item = lv_obj_get_child(menu.page.body, 0);
        auto* words = lv_obj_get_child(item, 0);
        assert(lv_obj_get_style_bg_opa(words, LV_PART_MAIN) == LV_OPA_TRANSP);
        lv_obj_add_state(item, LV_STATE_PRESSED);
        render(dir, ("menu-" + orientation + "-pressed").c_str());
        lv_obj_clean(lv_scr_act());
    }
    for (bool portrait : {false, true}) {
        size(portrait ? 320 : 480, portrait ? 480 : 320);
        const std::string orientation = portrait ? "portrait" : "landscape";
        lv_obj_t *first, *confirm;
        auto setup = SettingsFormView::initialPin(first, confirm, click);
        lv_obj_update_layout(setup.page.root);
        inside(first, setup.page.body);
        inside(confirm, setup.page.body);
        assert(lv_obj_has_flag(lv_obj_get_child(lv_obj_get_child(setup.page.root, 0), 0), LV_OBJ_FLAG_HIDDEN));
        assert(lv_obj_get_child_cnt(lv_obj_get_parent(setup.submit)) == 1);
        assert(lv_textarea_get_password_mode(first) && lv_textarea_get_password_mode(confirm));
        textFits(setup.page.root);
        render(dir, ("create-pin-" + orientation).c_str());
        lv_event_send(first, LV_EVENT_CLICKED, nullptr);
        lv_event_send(setup.keyboard, LV_EVENT_READY, nullptr);
        assert(lv_keyboard_get_textarea(setup.keyboard) == confirm);
        inside(confirm, setup.page.body);
        lv_event_send(setup.keyboard, LV_EVENT_CANCEL, nullptr);
        assert(lv_obj_is_valid(setup.page.root) && lv_obj_has_flag(setup.keyboard, LV_OBJ_FLAG_HIDDEN));
        lv_obj_clean(lv_scr_act());
        auto change = SettingsFormView::form("Change PIN", "Save", true, click, click);
        lv_obj_t* fields[] = {
            SettingsFormView::field(change, "Current PIN", true, 0, true),
            SettingsFormView::field(change, "New PIN", true, 0, true),
            SettingsFormView::field(change, "Confirm PIN", true, 0, true)
        };
        lv_obj_update_layout(change.page.root);
        textFits(change.page.root);
        for (auto* field : fields) inside(field, change.page.body);
        assert(lv_obj_get_scroll_bottom(change.page.body) <= 0);
        render(dir, ("pin-change-" + orientation).c_str());
        const int before = actions;
        for (auto* field : fields) {
            lv_event_send(field, LV_EVENT_CLICKED, nullptr);
            lv_obj_update_layout(change.page.root);
            inside(field, change.page.body);
            assert(lv_keyboard_get_textarea(change.keyboard) == field);
            assert(lv_textarea_get_password_mode(field));
            lv_textarea_set_text(field, "");
            lv_textarea_add_text(field, "1a2b3c4");
            assert(std::string(lv_textarea_get_text(field)) == "1234");
            assert(lv_obj_get_y(lv_obj_get_parent(change.submit)) + 52 <= lv_obj_get_y(change.keyboard));
            for (uint16_t i = 0; ; ++i) {
                const char* text = lv_btnmatrix_get_btn_text(change.keyboard, i);
                if (!text) break;
                if (text[0] >= '0' && text[0] <= '9' && text[1] == '\0')
                    assert(lv_btnmatrix_has_btn_ctrl(change.keyboard, i, LV_BTNMATRIX_CTRL_NO_REPEAT));
            }
            lv_event_send(change.keyboard, LV_EVENT_READY, nullptr);
            assert(lv_obj_has_flag(change.keyboard, LV_OBJ_FLAG_HIDDEN));
            assert(actions == before); // PIN edit Done must not save the form.
        }
        lv_event_send(fields[2], LV_EVENT_CLICKED, nullptr);
        render(dir, ("pin-change-" + orientation + "-keyboard").c_str());
        lv_obj_clean(lv_scr_act());
        auto gate = SettingsFormView::form("Enter PIN", "Continue", true, click, click);
        auto* pin = SettingsFormView::field(gate, "Enter PIN", true);
        lv_obj_add_event_cb(gate.keyboard, click, LV_EVENT_READY, nullptr);
        SettingsFormView::focus(gate.keyboard, pin);
        lv_obj_update_layout(gate.page.root);
        inside(pin, gate.page.body);
        render(dir, ("pin-gate-" + orientation).c_str());
        lv_event_send(gate.keyboard, LV_EVENT_READY, nullptr);
        assert(actions == before + 1); // Verification Done submits exactly once.
        assert(lv_obj_get_parent(gate.keyboard) == gate.page.root);
        lv_obj_del(gate.page.root);
        assert(lv_obj_get_child_cnt(lv_scr_act()) == 0); // No orphan keypad after closing a gate.
        auto wifi = SettingsFormView::form("Connect to WiFi", "Connect", false, click, click);
        auto entry = SettingsFormView::wifiPassword(wifi, "A-very-long-WiFi-network-name-12345");
        auto* password = entry.field;
        SettingsFormView::focus(wifi.keyboard, password);
        lv_obj_update_layout(wifi.page.root);
        inside(password, wifi.page.body);
        inside(entry.show, portrait ? wifi.page.body : lv_obj_get_parent(wifi.submit));
        lv_area_t fieldArea, checkboxArea, keyboardArea;
        lv_obj_get_coords(password, &fieldArea);
        lv_obj_get_coords(entry.show, &checkboxArea);
        lv_obj_get_coords(wifi.keyboard, &keyboardArea);
        assert(fieldArea.y2 < checkboxArea.y1 && checkboxArea.y2 < keyboardArea.y1);
        assert(std::string(lv_checkbox_get_text(entry.show)) == "Show password");
        assert(lv_textarea_get_password_mode(password) && !lv_obj_has_state(entry.show, LV_STATE_CHECKED));
        const std::string sample = "Test 55 #example";
        lv_textarea_set_text(password, sample.c_str());
        lv_textarea_set_cursor_pos(password, 4);
        auto displayed = [&]() { return std::string(lv_label_get_text(lv_textarea_get_label(password))); };
        auto toggle = [&](bool show) {
            lv_event_send(entry.show, LV_EVENT_PRESSED, nullptr);
            lv_event_send(entry.show, LV_EVENT_RELEASED, nullptr);
            assert(lv_obj_has_state(entry.show, LV_STATE_CHECKED) == show);
            assert(lv_textarea_get_password_mode(password) != show);
            assert((displayed() == sample) == show);
            assert(sample == lv_textarea_get_text(password));
            assert(lv_textarea_get_cursor_pos(password) == 4);
        };
        assert(displayed() != sample);
        render(dir, ("wifi-password-" + orientation).c_str());
        toggle(true);
        assert(!lv_obj_has_flag(wifi.keyboard, LV_OBJ_FLAG_HIDDEN));
        render(dir, ("wifi-password-" + orientation + "-visible").c_str());
        toggle(false);
        toggle(true);
        lv_event_send(wifi.keyboard, LV_EVENT_READY, nullptr);
        assert(lv_textarea_get_password_mode(password) && !lv_obj_has_state(entry.show, LV_STATE_CHECKED));
        assert(sample == lv_textarea_get_text(password));
        lv_event_send(password, LV_EVENT_CLICKED, nullptr);
        toggle(true);
        lv_event_send(wifi.submit, LV_EVENT_CLICKED, nullptr);
        assert(lv_textarea_get_password_mode(password) && !lv_obj_has_state(entry.show, LV_STATE_CHECKED));
        assert(sample == lv_textarea_get_text(password));
        lv_event_send(wifi.keyboard, LV_EVENT_CANCEL, nullptr);
        assert(lv_obj_has_flag(wifi.keyboard, LV_OBJ_FLAG_HIDDEN));
        lv_obj_clear_flag(wifi.status, LV_OBJ_FLAG_HIDDEN);
        lv_label_set_text(wifi.status, "Connection failed. Check the password and retry.");
        lv_obj_update_layout(wifi.page.root);
        textFits(wifi.page.root);
        render(dir, ("wifi-password-" + orientation + "-failed").c_str());
        lv_obj_clean(lv_scr_act());
        auto list = SettingsView::page("WiFi Networks", click);
        auto* scan = SettingsView::singleActionFooter(list, "Scan", click);
        for (int i = 0; i < 9; ++i)
            SettingsView::row(list.body, "A-very-long-WiFi-network-name-12345", "-56 dBm / Secured", LV_SYMBOL_RIGHT, click, 64);
        lv_obj_update_layout(list.root);
        textFits(list.root);
        inside(scan, lv_obj_get_parent(scan));
        render(dir, ("wifi-list-" + orientation).c_str());
        lv_obj_scroll_to_y(list.body, 1000, LV_ANIM_OFF);
        assert(lv_obj_get_y(lv_obj_get_child(list.root, 0)) == 0);
        assert(lv_obj_get_y(lv_obj_get_parent(scan)) == height - 52);
        lv_obj_clean(lv_scr_act());
        unsigned pageSize = ClientsListView::pageSize(30);
        unsigned pageCount = (30 + pageSize - 1) / pageSize;
        for (unsigned pageIndex = 0; pageIndex < pageCount; ++pageIndex) {
            auto clients = ClientsListView::page(30, pageIndex, click, click, click);
            assert(clients.index == pageIndex);
            assert(clients.begin == pageIndex * pageSize);
            assert(clients.end <= (pageIndex + 1) * pageSize && clients.end <= 30);
            for (unsigned i = clients.begin; i < clients.end; ++i)
                ClientsListView::clientRow(clients.page.body,
                    i % 2 ? "" : "A client name long enough to need truncation on a narrow display",
                    "0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef",
                    i % 2 ? "Date unknown" : "Connected 2026-11-05 00:00 UTC", "Ask each time");
            lv_obj_update_layout(clients.page.root);
            textFits(clients.page.root);
            assert(lv_obj_get_scroll_bottom(clients.page.body) <= 0);
            lv_mem_monitor_t memory;
            lv_mem_monitor(&memory);
            assert(memory.free_biggest_size >= 2048);
            render(dir, ("clients-list-" + orientation + "-" + std::to_string(pageIndex)).c_str());
            lv_obj_clean(lv_scr_act());
        }
        auto clamped = ClientsListView::page(7, 4, click, click, click);
        assert(clamped.begin < 7 && clamped.end == 7);
        lv_obj_clean(lv_scr_act());
        auto empty = ClientsListView::page(0, 4, click, click, click);
        assert(empty.index == 0 && empty.begin == 0 && empty.end == 0);
        render(dir, ("clients-empty-" + orientation).c_str());
        lv_obj_clean(lv_scr_act());
        // PIN overlays must coexist with the settings menu within the device's 32 KB LVGL pool.
        auto menu = SettingsView::menu("AP Mode Active", true,
            click, click, click, click, click, click, click, click);
        auto auth = SettingsFormView::form("Enter PIN", "Continue", true, click, click);
        auto* authField = SettingsFormView::field(auth, "Enter PIN", true);
        SettingsFormView::focus(auth.keyboard, authField);
        lv_obj_update_layout(auth.page.root);
        inside(authField, auth.page.body);
        render(dir, ("pin-over-settings-" + orientation).c_str());
        lv_obj_clean(lv_scr_act());
    }
    std::puts("Layout bounds, all rotations, scroll, status overflow and keyboard checks passed");
}
