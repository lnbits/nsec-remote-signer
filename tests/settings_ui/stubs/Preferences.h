#pragma once
#include "Arduino.h"
#include <map>
#include <cassert>

// In-memory NVS replacement with controllable open/write failures.
class Preferences {
    bool open = false;
    bool pinNamespace = false;
public:
    inline static std::map<String, String> strings;
    inline static std::map<String, bool> bools;
    inline static std::map<String, String> pinStrings;
    inline static bool failOpen = false;
    inline static bool failWrite = false;
    bool begin(const char* name, bool = false) {
        assert(String(name) == "shop-config" || String(name) == "pin-config");
        pinNamespace = String(name) == "pin-config";
        open = !failOpen;
        return open;
    }
    void end() { open = false; }
    bool isKey(const char* key) {
        assert(open);
        return (pinNamespace ? pinStrings : strings).count(key) != 0;
    }
    bool remove(const char* key) {
        assert(open);
        return !failWrite && (pinNamespace ? pinStrings : strings).erase(key) != 0;
    }
    String getString(const char* key, const char* fallback) {
        assert(open);
        auto& values = pinNamespace ? pinStrings : strings;
        return values.count(key) ? values[key] : String(fallback);
    }
    bool getBool(const char* key, bool fallback) {
        assert(open);
        return bools.count(key) ? bools[key] : fallback;
    }
    size_t putString(const char* key, const String& value) {
        assert(open);
        if (failWrite) return 0;
        auto& values = pinNamespace ? pinStrings : strings;
        values[key] = value;
        return value.length();
    }
    size_t putBool(const char* key, bool value) {
        assert(open);
        if (failWrite) return 0;
        bools[key] = value;
        return sizeof(uint8_t);
    }
};
