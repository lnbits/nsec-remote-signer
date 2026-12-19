#pragma once
#include <Arduino.h>
namespace Settings {
enum class PinState { Unavailable, Setup, Ready };
PinState pinState();
void loadPinSettings();
bool validNewPin(const String& pin);
bool resetPin();
bool setCurrentPin(const String& pin);
bool verifyPin(const String& pin);
}
