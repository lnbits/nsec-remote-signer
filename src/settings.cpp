#include "settings.h"
#include "settings_form_view.h"
#include "app.h"
#include "ui.h"
#include "wifi_manager.h"

namespace Settings {
namespace {
SettingsFormView::Form pinForm{};
lv_obj_t* pinRoot = nullptr;
lv_obj_t* pinFields[3] = {};
enum class PinPurpose { Setup, Change, Clients, AccessPoint, PairingQR };
PinPurpose pinPurpose = PinPurpose::Change;

void closePinForm() {
    if (pinRoot) lv_obj_del(pinRoot);
}
void trackPinForm() {
    pinRoot = pinForm.page.root;
    lv_obj_add_event_cb(pinRoot, [](lv_event_t*) {
        pinRoot = nullptr;
        pinForm = {};
        for (auto& field : pinFields) field = nullptr;
    }, LV_EVENT_DELETE, nullptr);
}
void cancelPin(lv_event_t*) {
    App::resetActivityTimer();
    closePinForm();
}
void submitPin(lv_event_t*) {
    App::resetActivityTimer();
    if (!pinRoot || !pinFields[0]) return;
    const bool setup = pinPurpose == PinPurpose::Setup;
    if (setup && pinState() != PinState::Setup) return;
    if (!setup && !verifyPin(String(lv_textarea_get_text(pinFields[0])))) {
        lv_textarea_set_text(pinFields[0], "");
        SettingsFormView::focus(pinForm.keyboard, pinFields[0]);
        UI::showErrorToast("Incorrect PIN");
        return;
    }
    if (setup || pinPurpose == PinPurpose::Change) {
        auto* first = pinFields[setup ? 0 : 1];
        auto* confirm = pinFields[setup ? 1 : 2];
        String next(lv_textarea_get_text(first));
        if (!validNewPin(next)) {
            SettingsFormView::focus(pinForm.keyboard, first);
            UI::showErrorToast(next.length() < 4 ? "PIN must be at least 4 digits" : "Choose a different PIN");
            return;
        }
        if (next != lv_textarea_get_text(confirm)) {
            lv_textarea_set_text(confirm, "");
            SettingsFormView::focus(pinForm.keyboard, confirm);
            UI::showErrorToast("New PINs do not match");
            return;
        }
        if (!setCurrentPin(next)) {
            UI::showErrorToast("Could not save PIN");
            return;
        }
        closePinForm();
        if (!setup) UI::showSuccessToast("PIN updated");
        return;
    }
    PinPurpose destination = pinPurpose;
    closePinForm();
    if (destination == PinPurpose::Clients) UI::loadScreen(UI::SCREEN_CLIENTS);
    else if (destination == PinPurpose::PairingQR) UI::showPairingQRCode();
    else WiFiManager::startAPMode();
}
void showVerification(PinPurpose purpose) {
    closePinForm();
    pinPurpose = purpose;
    pinForm = SettingsFormView::form("Enter PIN", "Continue", true, cancelPin, submitPin);
    trackPinForm();
    pinFields[0] = SettingsFormView::field(pinForm, "Enter PIN", true);
    // Keyboard Done retains the existing submit behaviour for PIN gates.
    lv_obj_add_event_cb(pinForm.keyboard, submitPin, LV_EVENT_READY, nullptr);
    SettingsFormView::focus(pinForm.keyboard, pinFields[0]);
}
}

void init() { loadFromPreferences(); }
void cleanup() { closePinForm(); }
void resetToDefaults() {
    Preferences storage;
    if (storage.begin("config", false)) { storage.clear(); storage.end(); }
    if (!regenerateAPPassword() || !resetPin()) {
        UI::showErrorToast("Could not reset settings");
        return;
    }
    saveWakeScreenOnSigning(true);
    ESP.restart();
}
void loadFromPreferences() {
    loadDeviceSettings();
    loadPinSettings();
}
void showInitialPinSetup() {
    closePinForm();
    if (pinState() == PinState::Unavailable) {
        auto page = SettingsView::page("PIN unavailable", nullptr);
        auto* text = SettingsView::label(page.body, "Could not read PIN storage. Restart the device to retry.");
        lv_obj_set_width(text, lv_pct(100));
        return;
    }
    if (pinState() != PinState::Setup) return;
    pinPurpose = PinPurpose::Setup;
    pinForm = SettingsFormView::initialPin(pinFields[0], pinFields[1], submitPin);
    trackPinForm();
}
void showPinManagementScreen() {
    closePinForm();
    pinPurpose = PinPurpose::Change;
    pinForm = SettingsFormView::form("Change PIN", "Save", true, cancelPin, submitPin);
    trackPinForm();
    pinFields[0] = SettingsFormView::field(pinForm, "Current PIN", true, 0, true);
    pinFields[1] = SettingsFormView::field(pinForm, "New PIN", true, 0, true);
    pinFields[2] = SettingsFormView::field(pinForm, "Confirm PIN", true, 0, true);
}
void hidePinManagementScreen() { closePinForm(); }
void showPinVerificationScreen(bool forClients) {
    showVerification(forClients ? PinPurpose::Clients : PinPurpose::AccessPoint);
}
void showPinVerificationScreenForQR() { showVerification(PinPurpose::PairingQR); }
void cleanupPinVerificationQRKeyboard() {
    if (pinPurpose == PinPurpose::PairingQR) closePinForm();
}
}
