#include "bounded_json.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using nostr::json::parse;
using nostr::json::isSigningEnvelope;
static const std::string pub(64, 'a');
static std::string envelope(const std::string& content) {
    return "[\"EVENT\",\"signer\",{\"kind\":24133,\"pubkey\":\"" + pub +
           "\",\"tags\":[[\"p\",\"peer\"]],\"content\":\"" + content + "\"}]";
}
int main() {
    DynamicJsonDocument doc(0);
    assert(doc.capacity() == 0);
    const std::string wire = envelope("abc?iv=xyz");
    // A WebSocket buffer is length-delimited, not necessarily NUL-terminated.
    std::vector<char> buffer(wire.begin(), wire.end());
    assert(!parse(doc, buffer.data(), buffer.size(), 10000, 8192));
    assert(isSigningEnvelope(doc));
    assert(std::string(doc[2]["content"].as<const char*>()) == "abc?iv=xyz");
    size_t smallCapacity = doc.capacity();
    assert(smallCapacity < 8192);
    assert(buffer == std::vector<char>(wire.begin(), wire.end())); // No zero-copy mutation.

    for (size_t n : {size_t(32), size_t(256), size_t(1024), size_t(4096), size_t(90000)}) {
        std::string large = envelope(std::string(n, 'x'));
        assert(!parse(doc, large.c_str(), large.size(), nostr::json::MAX_ENVELOPE_BYTES,
                      nostr::json::MAX_ENVELOPE_CAPACITY));
        assert(isSigningEnvelope(doc));
        assert(doc[2]["content"].as<JsonString>().size() == n);
        size_t capacity = doc.capacity();
        assert(!parse(doc, wire.c_str(), wire.size(), nostr::json::MAX_ENVELOPE_BYTES,
                      nostr::json::MAX_ENVELOPE_CAPACITY));
        assert(doc.capacity() == capacity); // Reuse rather than reallocate per message.
    }

    // Preserve the full documented request budget, reject a larger frame before allocation.
    const std::string prefix = "{\"content\":\"";
    std::string maximum = prefix + std::string(nostr::json::MAX_REQUEST_BYTES - prefix.size() - 2, 'x') + "\"}";
    DynamicJsonDocument request(0);
    assert(!parse(request, maximum.c_str(), maximum.size(), nostr::json::MAX_REQUEST_BYTES,
                  nostr::json::MAX_REQUEST_CAPACITY));
    DynamicJsonDocument oversized(0);
    maximum += " ";
    assert(parse(oversized, maximum.c_str(), maximum.size(), nostr::json::MAX_REQUEST_BYTES,
                 nostr::json::MAX_REQUEST_CAPACITY) == DeserializationError::InvalidInput);
    assert(oversized.capacity() == 0);

    // JSON with many small nodes needs more storage than its input byte count.
    std::string nodes = "[0";
    for (int i = 0; i < 400; ++i) nodes += ",0";
    nodes += "]";
    DynamicJsonDocument grown(0);
    assert(!parse(grown, nodes.c_str(), nodes.size(), 10000, 32768));
    assert(grown.size() == 401 && grown.capacity() > 2048);
    assert(parse(grown, nodes.c_str(), nodes.size(), 10000, 1024) == DeserializationError::NoMemory);
    assert(grown.isNull() && grown.capacity() <= 1024);

    const std::vector<std::string> invalid = {
        "[\"NOTICE\",\"mentions EVENT and 24133\"]",
        "[\"OK\",\"id\",true,\"EVENT 24133\"]",
        "[\"EVENT\",\"signer\",{\"kind\":1,\"pubkey\":\"" + pub + "\",\"content\":\"24133\"}]",
        "[\"EVENT\",\"signer\",{\"kind\":\"24133\",\"pubkey\":\"" + pub + "\",\"content\":\"x\"}]",
        "[\"EVENT\",\"signer\",{\"kind\":24133,\"pubkey\":\"bad\",\"content\":\"x\"}]",
        "[\"EVENT\",\"signer\",{\"kind\":24133,\"pubkey\":\"" + std::string(64,'z') + "\",\"content\":\"x\"}]",
        "[\"EVENT\",\"signer\",{\"kind\":24133,\"pubkey\":\"" + pub + "\",\"content\":123}]",
        envelope(""), envelope("a\\u0000b"), "[\"EVENT\"]", "{}"
    };
    for (const auto& input : invalid) {
        assert(!parse(doc, input.c_str(), input.size(), 10000, 8192));
        assert(!isSigningEnvelope(doc));
    }
    assert(!parse(doc, wire.c_str(), wire.size(), 10000, 8192));
    assert(parse(doc, wire.c_str(), wire.size()-1, 10000, 8192));
    assert(doc.isNull());
    assert(parse(doc, wire.c_str(), wire.size(), wire.size()-1, 8192) == DeserializationError::InvalidInput);
    assert(doc.isNull());
    std::string trailing = wire + "[]";
    assert(parse(doc, trailing.c_str(), trailing.size(), 10000, 8192) == DeserializationError::InvalidInput);
    assert(doc.isNull());
    std::string padded = wire + " \n\t\r";
    assert(!parse(doc, padded.c_str(), padded.size(), 10000, 8192));
    assert(isSigningEnvelope(doc));
    std::string embedded = wire;
    embedded.replace(2, 5, "EVENT\\u0000junk");
    assert(!parse(doc, embedded.c_str(), embedded.size(), 10000, 8192));
    assert(!isSigningEnvelope(doc));
    assert(parse(doc, nullptr, 0, 10000, 8192) == DeserializationError::EmptyInput);
    assert(doc.isNull());
    assert(parse(doc, wire.c_str(), wire.size(), 10000, 0) == DeserializationError::NoMemory);
    assert(doc.isNull());
    std::cout << "PASS: bounded parsing, growth/reuse, node and input limits, malformed frames, exact lengths and routing\n";
    std::cout << "Small envelope JSON capacity on host: " << smallCapacity << " bytes\n";
}
