#pragma once
#include <Arduino.h>
namespace Settings {
void loadPinSettings();
bool setCurrentPin(const String& pin);
bool verifyPin(const String& pin);
}
