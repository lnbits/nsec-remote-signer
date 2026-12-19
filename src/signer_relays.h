#pragma once
#include <string>
#include <cstring>
#include <Nostr.h>
#include <ArduinoJson.h>

namespace Relay {
constexpr unsigned MAX_RELAYS = 3; // Arduino Nostr v2 PSRAM profile
constexpr const char* DEFAULTS[] = {"wss://nrs.primal.net", "wss://relay.nip46.com"};
constexpr unsigned DEFAULT_COUNT = sizeof(DEFAULTS) / sizeof(*DEFAULTS);
static_assert(DEFAULT_COUNT <= MAX_RELAYS, "Defaults must fit the active relay pool");

inline bool add(Nostr::RelayPool& pool, const char* url, size_t length) {
    if (!url || length != strlen(url) || length > 192) return false;
    // Do not count a second spelling of the same host's root as redundancy.
    auto comparable = [](const char* value) {
        std::string s(value);
        size_t path = s.find_first_of("/?", 6);
        for (size_t i = 6; i < s.size() && i < path; ++i)
            if (s[i] >= 'A' && s[i] <= 'Z') s[i] += 'a' - 'A';
        if (path != std::string::npos && s.substr(path) == "/") s.pop_back();
        return s;
    };
    for (unsigned i = 0; i < pool.count(); ++i)
        if (comparable(pool.url(i)) == comparable(url)) return false;
    return pool.primary(url);
}

inline bool defaults(Nostr::RelayPool& pool) {
    for (auto url : DEFAULTS) if (!pool.primary(url)) return false;
    return true;
}

inline bool usesDefaults(const Nostr::RelayPool& pool) {
    if (pool.count() != DEFAULT_COUNT) return false;
    for (unsigned i = 0; i < DEFAULT_COUNT; ++i)
        if (strcmp(pool.url(i), DEFAULTS[i])) return false;
    return true;
}

// Decode into a temporary pool. Never activate part of a malformed saved list.
inline bool load(Nostr::RelayPool& out, const char* json, const char* legacy) {
    Nostr::RelayPool pool;
    if (json) {
        StaticJsonDocument<JSON_ARRAY_SIZE(MAX_RELAYS) + MAX_RELAYS * 193> doc;
        if (deserializeJson(doc, json) || !doc.is<JsonArray>() || !doc.size()) return false;
        for (JsonVariantConst entry : doc.as<JsonArrayConst>()) {
            if (!entry.is<const char*>()) return false;
            JsonString url = entry.as<JsonString>();
            if (!add(pool, url.c_str(), url.size())) return false;
        }
    } else {
        std::string url = legacy ? legacy : "";
        if (url.compare(0, 5, "ws://") == 0) url.replace(0, 5, "wss://");
        if (!url.empty() && url.find("://") == std::string::npos) url.insert(0, "wss://");
        if (url.empty() || url == "wss://relay.nostrconnect.com" || url == "wss://relay.nostrconnect.com/") {
            if (!defaults(pool)) return false;
        } else if (!add(pool, url.c_str(), url.size())) return false;
    }
    out = pool;
    return true;
}

inline std::string json(const Nostr::RelayPool& pool) {
    StaticJsonDocument<JSON_ARRAY_SIZE(MAX_RELAYS)> doc;
    auto list = doc.to<JsonArray>();
    for (unsigned i = 0; i < pool.count(); ++i) list.add(pool.url(i));
    std::string result;
    serializeJson(doc, result);
    return result;
}

inline std::string bunker(const Nostr::RelayPool& pool, const char* device, const char* secret) {
    if (strlen(device) != 64 || !pool.count() || strlen(secret) != 64) return {};
    const char digits[] = "0123456789ABCDEF";
    std::string uri = std::string("bunker://") + device;
    for (unsigned i = 0; i < pool.count(); ++i) {
        uri += i ? "&relay=" : "?relay=";
        for (const char* p = pool.url(i); *p; ++p) {
            const unsigned char c = *p;
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || strchr("-._~:/", c)) uri += char(c);
            else {
                uri += '%';
                uri += digits[c >> 4];
                uri += digits[c & 15];
            }
        }
    }
    return uri + "&secret=" + secret;
}
}
