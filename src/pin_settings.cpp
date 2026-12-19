#include "pin_settings.h"
#include <Preferences.h>

namespace Settings {
namespace {
String currentPin;
PinState state = PinState::Unavailable;
constexpr char obsoletePin[] = "1234";
}
PinState pinState() { return state; }
bool validNewPin(const String& pin) {
    if (pin.length() < 4 || pin == obsoletePin) return false;
    for (size_t i = 0; i < pin.length(); ++i)
        if (pin[i] < '0' || pin[i] > '9') return false;
    return true;
}
void loadPinSettings() {
    currentPin = "";
    state = PinState::Unavailable;
    Preferences storage;
    // Create the namespace on a new device. A storage error must never let
    // someone replace an existing PIN by going through first-time setup.
    if (!storage.begin("pin-config", false)) return;
    if (!storage.isKey("pin")) {
        state = PinState::Setup;
    } else {
        currentPin = storage.getString("pin", "");
        if (currentPin == obsoletePin) state = PinState::Setup;
        else if (validNewPin(currentPin)) state = PinState::Ready;
    }
    storage.end();
}
bool setCurrentPin(const String& pin) {
    if (state == PinState::Unavailable || !validNewPin(pin)) return false;
    Preferences storage;
    if (!storage.begin("pin-config", false)) return false;
    bool saved = storage.putString("pin", pin) == pin.length();
    storage.end();
    if (saved) {
        currentPin = pin;
        state = PinState::Ready;
    }
    return saved;
}
bool resetPin() {
    Preferences storage;
    if (!storage.begin("pin-config", false)) return false;
    bool removed = !storage.isKey("pin") || storage.remove("pin");
    storage.end();
    if (removed) {
        currentPin = "";
        state = PinState::Setup;
    }
    return removed;
}
bool verifyPin(const String& pin) { return state == PinState::Ready && pin == currentPin; }
}
