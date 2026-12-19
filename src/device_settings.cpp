#include "device_settings.h"
#include <Preferences.h>
#include <esp_system.h>

namespace Settings {
namespace {
String apPassword;
constexpr char obsoletePassword[] = "GoodMorning21";
bool validPassword(const String& value) {
    return value.length() >= 8 && value.length() <= 63 && value != obsoletePassword;
}
bool wakeScreenOnSigning = true;
}

void loadDeviceSettings() {
    apPassword = "";
    Preferences storage;
    if (!storage.begin("shop-config", false)) return;
    String stored = storage.getString("ap_password", "");
    if (validPassword(stored)) apPassword = stored;
    wakeScreenOnSigning = storage.getBool("wake_signing", true);
    storage.end();
}

// Called with the WiFi radio running so the ESP32 hardware RNG has entropy.
bool regenerateAPPassword() {
    constexpr char alphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
    static_assert(sizeof(alphabet) == 33, "Use a 32-symbol password alphabet");
    uint8_t random[16];
    esp_fill_random(random, sizeof(random));
    char password[17] = {};
    for (size_t i = 0; i < sizeof(random); ++i) password[i] = alphabet[random[i] & 31];
    return saveAPPassword(password);
}

bool ensureAPPassword() {
    if (validPassword(apPassword)) return true;
    Preferences storage;
    if (!storage.begin("shop-config", false)) return false;
    const bool exists = storage.isKey("ap_password");
    String stored = storage.getString("ap_password", "");
    storage.end();
    if (validPassword(stored)) {
        apPassword = stored;
        return true;
    }
    if (exists && !stored.length()) return false; // Could not read an existing password.
    return regenerateAPPassword();
}

String getAPPassword() { return apPassword; }
bool getWakeScreenOnSigning() { return wakeScreenOnSigning; }

bool saveAPPassword(const String& password) {
    if (!validPassword(password)) return false;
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
