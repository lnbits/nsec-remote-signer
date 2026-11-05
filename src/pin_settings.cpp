#include "pin_settings.h"
#include <Preferences.h>

namespace Settings {
namespace { String currentPin = "1234"; }
void loadPinSettings() {
    Preferences storage;
    if (!storage.begin("pin-config", true)) return;
    currentPin = storage.getString("pin", "1234");
    storage.end();
}
bool setCurrentPin(const String& pin) {
    if (pin.length() < 4) return false;
    Preferences storage;
    if (!storage.begin("pin-config", false)) return false;
    bool saved = storage.putString("pin", pin) == pin.length();
    storage.end();
    if (saved) currentPin = pin;
    return saved;
}
bool verifyPin(const String& pin) { return pin == currentPin; }
}
