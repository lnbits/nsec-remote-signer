#include "device_settings.h"
#include "pin_settings.h"
#include <Preferences.h>
#include <esp_system.h>
#include <cassert>
#include <iostream>

int main() {
    using namespace Settings;
    loadDeviceSettings();
    assert(getWakeScreenOnSigning());
    assert(getAPPassword().empty());
    Preferences::failWrite = true;
    assert(!ensureAPPassword() && getAPPassword().empty());
    Preferences::failWrite = false;
    assert(ensureAPPassword());
    const auto initial = getAPPassword();
    assert(initial.length() == 16 && Preferences::strings.at("ap_password") == initial);
    const auto calls = randomCalls;
    loadDeviceSettings();
    assert(ensureAPPassword() && getAPPassword() == initial && randomCalls == calls);
    Preferences::strings["ap_password"] = "GoodMorning21";
    loadDeviceSettings();
    assert(getAPPassword().empty() && ensureAPPassword());
    const auto migrated = getAPPassword();
    assert(migrated != "GoodMorning21" && migrated != initial && migrated.length() == 16);
    assert(!saveAPPassword("GoodMorning21"));
    assert(!saveAPPassword("short"));
    assert(!saveAPPassword(String(64, 'x')));
    assert(getAPPassword() == migrated);
    assert(saveWakeScreenOnSigning(false));
    assert(!getWakeScreenOnSigning());
    assert(Preferences::bools.at("wake_signing") == false);
    assert(saveAPPassword("changed-password"));
    assert(!getWakeScreenOnSigning());
    assert(Preferences::strings.at("ap_password") == "changed-password");
    // Simulate reloading a device with the stored preferences.
    loadDeviceSettings();
    assert(!getWakeScreenOnSigning());
    assert(getAPPassword() == "changed-password");
    // Neither failed operation may change the active value or the other key.
    for (bool opening : {false, true}) {
        Preferences::failOpen = opening;
        Preferences::failWrite = !opening;
        assert(!saveWakeScreenOnSigning(true));
        assert(!saveAPPassword("unsaved-draft"));
        assert(!getWakeScreenOnSigning());
        assert(getAPPassword() == "changed-password");
        assert(!Preferences::bools.at("wake_signing"));
        assert(Preferences::strings.at("ap_password") == "changed-password");
    }
    Preferences::failOpen = Preferences::failWrite = false;
    assert(saveWakeScreenOnSigning(true));
    assert(getAPPassword() == "changed-password");
    loadPinSettings();
    assert(pinState() == PinState::Setup && !verifyPin("") && !verifyPin("1234"));
    Preferences::pinStrings["pin"] = "1234";
    loadPinSettings();
    assert(pinState() == PinState::Setup && !verifyPin("1234"));
    assert(!setCurrentPin("1234") && !setCurrentPin("abcd"));
    Preferences::failWrite = true;
    assert(!setCurrentPin("5678") && pinState() == PinState::Setup);
    Preferences::failWrite = false;
    assert(!verifyPin("wrong"));
    assert(!setCurrentPin("123"));
    assert(setCurrentPin("5678"));
    assert(verifyPin("5678") && !verifyPin("1234"));
    assert(Preferences::pinStrings.at("pin") == "5678");
    loadPinSettings();
    assert(verifyPin("5678"));
    for (bool opening : {false, true}) {
        Preferences::failOpen = opening;
        Preferences::failWrite = !opening;
        assert(!setCurrentPin("9999"));
        assert(verifyPin("5678") && !verifyPin("9999"));
        assert(Preferences::pinStrings.at("pin") == "5678");
    }
    Preferences::failOpen = Preferences::failWrite = false;
    Preferences::failOpen = true;
    loadPinSettings();
    loadDeviceSettings();
    assert(!ensureAPPassword() && getAPPassword().empty());
    assert(pinState() == PinState::Unavailable && !verifyPin("5678"));
    Preferences::failOpen = false;
    assert(!setCurrentPin("9977"));
    loadPinSettings();
    assert(pinState() == PinState::Ready && verifyPin("5678"));
    assert(resetPin() && !verifyPin("5678"));
    loadPinSettings();
    assert(pinState() == PinState::Setup);
    std::cout << "Device/PIN settings: defaults, persistence, independent saves and failures passed\n";
}
