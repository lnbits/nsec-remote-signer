#include "device_settings.h"
#include <Preferences.h>

namespace Settings {
namespace {
String apPassword = "GoodMorning21";
bool wakeScreenOnSigning = true;
}

void loadDeviceSettings() {
    Preferences storage;
    if (!storage.begin("shop-config", true)) return;
    apPassword = storage.getString("ap_password", "GoodMorning21");
    wakeScreenOnSigning = storage.getBool("wake_signing", true);
    storage.end();
}

String getAPPassword() { return apPassword; }
bool getWakeScreenOnSigning() { return wakeScreenOnSigning; }

bool saveAPPassword(const String& password) {
    if (password.length() < 8 || password.length() > 63) return false;
    Preferences storage;
    if (!storage.begin("shop-config", false)) return false;
    bool saved = storage.putString("ap_password", password) == password.length();
    storage.end();
    if (saved) apPassword = password;
    return saved;
}

bool saveWakeScreenOnSigning(bool enabled) {
    Preferences storage;
    if (!storage.begin("shop-config", false)) return false;
    bool saved = storage.putBool("wake_signing", enabled) == sizeof(uint8_t);
    storage.end();
    if (saved) wakeScreenOnSigning = enabled;
    return saved;
}
}
