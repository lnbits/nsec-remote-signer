#pragma once
#include <Arduino.h>

namespace Settings {
void loadDeviceSettings();
bool ensureAPPassword();
bool regenerateAPPassword();
String getAPPassword();
bool saveAPPassword(const String& password);
bool getWakeScreenOnSigning();
bool saveWakeScreenOnSigning(bool enabled);
}
