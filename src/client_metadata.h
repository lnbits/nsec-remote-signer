#pragma once
#include <ArduinoJson.h>
#include "client_policy.h"

namespace ClientMetadata {
// Optional metadata is a display hint. Bad/missing metadata never grants access
// and must not break otherwise valid older clients' connect requests.
inline std::string name(JsonVariantConst value) {
    if (!value.is<const char*>()) return "";
    JsonString text = value.as<JsonString>();
    if (!text.c_str() || text.size() > 4096) return "";
    StaticJsonDocument<64> filter;
    filter["name"] = true;
    StaticJsonDocument<512> metadata;
    if (deserializeJson(metadata, text.c_str(), text.size(), DeserializationOption::Filter(filter),
                        DeserializationOption::NestingLimit(4)) || !metadata.is<JsonObject>()) return "";
    if (!metadata["name"].is<const char*>()) return "";
    JsonString candidate = metadata["name"].as<JsonString>();
    std::string result(candidate.c_str(), candidate.size());
    return ClientPolicies::validName(result) ? result : "";
}
}
