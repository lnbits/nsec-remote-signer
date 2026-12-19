#include "bounded_json.h"
#include <cassert>
#include <iostream>
#include <string>
#include <vector>

using SignerProtocol::parse;
static std::string requestJson(const std::string& content) {
    return R"({"id":"test","method":"nip44_encrypt","params":["peer",")" + content + R"("]})";
}
int main() {
    DynamicJsonDocument doc(0);
    assert(doc.capacity() == 0);
    const std::string wire = requestJson("abc?iv=xyz");
    // A request buffer is length-delimited, not necessarily NUL-terminated.
    std::vector<char> buffer(wire.begin(), wire.end());
    assert(!parse(doc, buffer.data(), buffer.size(), 10000, 8192));
    assert(std::string(doc["params"][1].as<const char*>()) == "abc?iv=xyz");
    size_t smallCapacity = doc.capacity();
    assert(smallCapacity < 8192);
    assert(buffer == std::vector<char>(wire.begin(), wire.end())); // No zero-copy mutation.

    for (size_t n : {size_t(32), size_t(256), size_t(1024), size_t(4096), size_t(90000)}) {
        std::string large = requestJson(std::string(n, 'x'));
        assert(!parse(doc, large.c_str(), large.size(), SignerProtocol::MAX_REQUEST_BYTES,
                      SignerProtocol::MAX_REQUEST_CAPACITY));
        assert(doc["params"][1].as<JsonString>().size() == n);
        size_t capacity = doc.capacity();
        assert(!parse(doc, wire.c_str(), wire.size(), SignerProtocol::MAX_REQUEST_BYTES,
                      SignerProtocol::MAX_REQUEST_CAPACITY));
        assert(doc.capacity() == capacity); // Reuse rather than reallocate per message.
    }

    // Preserve the full documented request budget, reject a larger frame before allocation.
    const std::string prefix = "{\"content\":\"";
    std::string maximum = prefix + std::string(SignerProtocol::MAX_REQUEST_BYTES - prefix.size() - 2, 'x') + "\"}";
    DynamicJsonDocument request(0);
    assert(!parse(request, maximum.c_str(), maximum.size(), SignerProtocol::MAX_REQUEST_BYTES,
                  SignerProtocol::MAX_REQUEST_CAPACITY));
    DynamicJsonDocument oversized(0);
    maximum += " ";
    assert(parse(oversized, maximum.c_str(), maximum.size(), SignerProtocol::MAX_REQUEST_BYTES,
                 SignerProtocol::MAX_REQUEST_CAPACITY) == DeserializationError::InvalidInput);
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
    assert(parse(doc, nullptr, 0, 10000, 8192) == DeserializationError::EmptyInput);
    assert(doc.isNull());
    assert(parse(doc, wire.c_str(), wire.size(), 10000, 0) == DeserializationError::NoMemory);
    assert(doc.isNull());
    std::cout << "PASS: bounded parsing, growth/reuse, node and input limits, malformed requests and exact lengths\n";
    std::cout << "Small request JSON capacity on host: " << smallCapacity << " bytes\n";
}
