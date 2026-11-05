#include "device_settings.h"
#include "pin_settings.h"
#include <Preferences.h>
#include <cassert>
#include <iostream>

int main() {
    using namespace Settings;
    loadDeviceSettings();
    assert(getWakeScreenOnSigning());
    assert(getAPPassword() == "GoodMorning21");
    assert(!saveAPPassword("short"));
    assert(!saveAPPassword(String(64, 'x')));
    assert(getAPPassword() == "GoodMorning21");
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
    assert(verifyPin("1234"));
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
    std::cout << "Device/PIN settings: defaults, persistence, independent saves and failures passed\n";
}
