#include "json_writer.h"
#include <cassert>
#include <string>
#include <iostream>
int main() {
    const std::string content = "quote\" slash\\ tab\t newline\n return\r backspace\b formfeed\f";
    StaticJsonDocument<512> doc;
    nostr::canonicalEvent(doc, "pubkey", 1700000000, 1, "[]", JsonString(content.data(), content.size()));
    std::string wire; serializeJson(doc, wire);
    assert(wire == "[0,\"pubkey\",1700000000,1,[],\"quote\\\" slash\\\\ tab\\t newline\\n return\\r backspace\\b formfeed\\f\"]");
    assert(!doc.overflowed());
    DynamicJsonDocument decoded(2048);
    assert(!deserializeJson(decoded, wire));
    assert(decoded[5].as<std::string>() == content);
    const std::string nul("x\0y",3);
    nostr::responseFields(doc, JsonString("a\"b"), JsonString(nul.data(), nul.size()));
    wire.clear(); serializeJson(doc, wire);
    assert(!deserializeJson(decoded, wire));
    assert(decoded["result"].as<std::string>() == nul);
    assert(decoded["id"].as<std::string>() == "a\"b");
    const std::string large(100000, 'x');
    nostr::canonicalEvent(doc, "key", 1, 1, "[]", JsonString(large.data(),large.size()));
    assert(!doc.overflowed() && doc.memoryUsage() < 512);
    wire.clear(); serializeJson(doc,wire); assert(wire.size() > 100000);
    std::cout << "PASS: canonical escaping, embedded NULs, response escaping and linked large content\n";
}
