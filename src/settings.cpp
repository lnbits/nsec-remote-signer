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
enum class PinPurpose { Change, Clients, AccessPoint, PairingQR };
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
    if (!verifyPin(String(lv_textarea_get_text(pinFields[0])))) {
        lv_textarea_set_text(pinFields[0], "");
        SettingsFormView::focus(pinForm.keyboard, pinFields[0]);
        UI::showErrorToast("Incorrect PIN");
        return;
    }
    if (pinPurpose == PinPurpose::Change) {
        String next(lv_textarea_get_text(pinFields[1]));
        if (next != String(lv_textarea_get_text(pinFields[2]))) {
            UI::showErrorToast("New PINs do not match");
            return;
        }
        if (next.length() < 4) {
            UI::showErrorToast("PIN must be at least 4 digits");
            return;
        }
        if (!setCurrentPin(next)) {
            UI::showErrorToast("Could not save PIN");
            return;
        }
        closePinForm();
        UI::showSuccessToast("PIN updated");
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
    setCurrentPin("1234");
    saveAPPassword("GoodMorning21");
    saveWakeScreenOnSigning(true);
}
void loadFromPreferences() {
    loadDeviceSettings();
    loadPinSettings();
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
