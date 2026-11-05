#pragma once
#include <Arduino.h>

namespace Settings {
void loadDeviceSettings();
String getAPPassword();
bool saveAPPassword(const String& password);
bool getWakeScreenOnSigning();
bool saveWakeScreenOnSigning(bool enabled);
}
