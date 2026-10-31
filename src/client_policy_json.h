#pragma once
#include "client_policy.h"
#include <ArduinoJson.h>
namespace ClientPolicyStorage {
inline void write(JsonDocument& doc,const ClientPolicies& clients) {
    doc.clear();JsonArray records=doc.to<JsonArray>();
    for(size_t i=0;i<clients.count;++i) {
        const auto& entry=clients.entries[i];JsonObject c=records.createNestedObject();
        c["key"]=entry.key.c_str();c["auto"]=entry.automatic;c["kinds"]=entry.kinds.c_str();
        c["auto_kinds"]=entry.automaticKinds.c_str();
    }
}
inline bool read(const JsonDocument& doc,ClientPolicies& clients) {
    clients=ClientPolicies{};
    if(!doc.is<JsonArrayConst>() || doc.size()>ClientPolicies::CAPACITY)return false;
    for(JsonObjectConst c:doc.as<JsonArrayConst>()) {
        if(!c["key"].is<const char*>() || !c["auto"].is<bool>() || !c["kinds"].is<const char*>() ||
           (c.containsKey("auto_kinds") && !c["auto_kinds"].is<const char*>()) ||
           !clients.add(c["key"].as<const char*>(),c["auto"],c["kinds"].as<const char*>(),
               c["auto_kinds"] | "")) {clients=ClientPolicies{};return false;}
    }
    return true;
}
}
