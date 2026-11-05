#pragma once
#include <Arduino.h>

namespace UI {
// Event kind names for display; unlisted inputs retain the "Kind <value>" fallback.
String getReadableEventKind(String eventKind);
}
