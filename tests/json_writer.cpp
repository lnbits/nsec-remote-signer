#include "signer_protocol.h"
#include <cassert>
#include <iostream>
#include <string>

int main() {
    DynamicJsonDocument doc(65536);
    SignerProtocol::EventFields view;
    auto valid = [&](const std::string& tags, const std::string& content = "text") {
        const std::string fields = R"({"kind":65535,"created_at":1700000001,"content":")" +
                                   content + R"(","tags":)" + tags + "}";
        assert(!deserializeJson(doc, fields));
        return view.read(doc.as<JsonObjectConst>());
    };
    assert(valid("[]", "") && view.tags[0] == nullptr);
    assert(valid(R"([["p","key","relay"],["emoji","🚀"],["single"],[""]])"));
    assert(!strcmp(view.tags[0][2], "relay") && !view.tags[0][3]);
    assert(!strcmp(view.tags[1][1], "🚀") && !view.tags[2][1] && !view.tags[4]);
    assert(!valid(R"([["a\u0000b"]])"));
    assert(!valid("[]", R"(a\u0000b)"));
    assert(!valid(R"([["a",42]])") && !valid("[[]]") && !valid("[1]") && !valid("null"));
    std::string tags = "[";
    for (int i = 0; i < 64; ++i) {
        if (i) tags += ",";
        tags += R"(["a","b","c"])";
    }
    assert(valid(tags + "]") && !view.tags[64] && !view.tags[63][3]);
    assert(!valid(tags + R"(,["z"]])"));
    tags = R"([["a")";
    for (int i = 1; i < 255; ++i) tags += R"(,"a")";
    assert(valid(tags + "]]") && !view.tags[0][255]);
    assert(!valid(tags + R"(,"a"]])"));
    assert(valid("[]"));
    doc["kind"] = 65536;
    assert(!view.read(doc.as<JsonObjectConst>()));
    std::cout << "PASS: v2 tag arrays, exact string lengths, embedded NUL rejection and field limits\n";
}
