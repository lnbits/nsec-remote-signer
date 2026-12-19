#pragma once
#include <ArduinoJson.h>
#include <Nostr.h>
#include "relay_state.h"

namespace SignerProtocol {
// Nostr v2 takes NUL-terminated strings. Reject requests we cannot represent
// exactly before asking the user to authorize them.
inline bool text(JsonVariantConst value) {
    if (!value.is<const char*>()) return false;
    JsonString s = value.as<JsonString>();
    return strlen(s.c_str()) == s.size();
}

// Borrow field strings from the job's document for one call to signEvent.
// Each tag consumes one of the 256 slots for its terminating nullptr.
struct EventFields {
    Nostr::Tag tags[65];
    const char* fields[256];

    bool read(JsonObjectConst event) {
        if (!event["kind"].is<uint16_t>() || !event["created_at"].is<uint32_t>() ||
            !text(event["content"]) || !event["tags"].is<JsonArrayConst>()) return false;
        size_t count = 0, used = 0;
        for (JsonVariantConst tag : event["tags"].as<JsonArrayConst>()) {
            if (!tag.is<JsonArrayConst>() || !tag.size() || count == 64 ||
                tag.size() >= 256 - used) return false;
            tags[count++] = fields + used;
            for (JsonVariantConst value : tag.as<JsonArrayConst>()) {
                if (!text(value)) return false;
                fields[used++] = value.as<const char*>();
            }
            fields[used++] = nullptr;
        }
        tags[count] = nullptr;
        return true;
    }
};

inline bool sign(const Nostr::Key& user, JsonObjectConst event, Nostr::Text& result) {
    EventFields view;
    return view.read(event) &&
           Nostr::signEvent(user, event["kind"], event["created_at"].as<uint32_t>(),
                            event["content"], view.tags, result, Relay::MAX_EVENT);
}

inline bool response(const char* id, const char* value, bool error, Nostr::Text& out) {
    StaticJsonDocument<128> doc;
    doc["id"] = id;
    doc[error ? "error" : "result"] = value;
    const size_t length = measureJson(doc);
    return !doc.overflowed() && out.resize(length) &&
           serializeJson(doc, out.data(), length + 1) == length;
}

inline bool wrap(const Nostr::Key& device, const char* peer, uint64_t now,
                 const char* json, bool legacy, Nostr::Text& event) {
    Nostr::Text cipher;
    if (now < 1577836800) return false;
    if (legacy) {
        if (!Nostr::Nip04::encrypt(device, peer, json, cipher)) return false;
    } else if (!Nostr::Nip44::encrypt(device, peer, json, cipher)) return false;
    const char* recipient[] = {"p", peer, nullptr};
    Nostr::Tag tags[] = {recipient, nullptr};
    return Nostr::signEvent(device, Relay::SIGNER_KIND, now, cipher.c_str(), tags,
                            event, Relay::MAX_EVENT);
}
}
