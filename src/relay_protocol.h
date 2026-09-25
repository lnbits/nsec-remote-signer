#pragma once
#include <ArduinoJson.h>
#include <string.h>
namespace Relay {
inline bool eventId(JsonVariantConst value) {
    if (!value.is<const char*>()) return false;
    JsonString id = value.as<JsonString>();
    if (id.size() != 64) return false;
    for (size_t i = 0; i < 64; ++i) {
        char c = id.c_str()[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}
inline bool acknowledgement(const JsonDocument& doc) {
    return doc.is<JsonArrayConst>() && doc.size() == 4 &&
        doc[0].is<const char*>() && doc[0].as<JsonString>().size() == 2 &&
        strcmp(doc[0], "OK") == 0 && eventId(doc[1]) &&
        doc[2].is<bool>() && doc[3].is<const char*>();
}
inline bool outgoingId(const char* wire, size_t length, char (&id)[65]) {
    StaticJsonDocument<128> filter;
    // ArduinoJson applies array filter element zero to every array member.
    filter[0]["id"] = true;
    StaticJsonDocument<256> doc;
    auto error = deserializeJson(doc, wire, length, DeserializationOption::Filter(filter));
    if (error || !doc.is<JsonArray>() || doc.size() != 2 || !eventId(doc[1]["id"])) return false;
    memcpy(id, doc[1]["id"].as<const char*>(), 65);
    return true;
}
}
