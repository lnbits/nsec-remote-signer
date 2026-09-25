#include "relay_state.h"
#include "relay_protocol.h"
#include "bounded_json.h"
#include <cassert>
#include <string>
#include <iostream>
using namespace Relay;
int main() {
    Connection c;
    assert(!c.due(0)); c.request(100); assert(c.due(100)); c.begin(100);
    assert(!c.due(100)); assert(!c.connectExpired(30099)); assert(c.connectExpired(30100));
    c.failed(30100); assert(c.failures == 1 && c.retryDelay == 5000);
    c.failed(30101); c.request(30102); // Duplicate callback/notification cannot reset backoff.
    assert(c.since == 30100 && c.failures == 1);
    assert(!c.due(35099)); assert(c.due(35100));
    for (int i = 0; i < 100; ++i) { c.begin(0); c.failed(100); }
    assert(c.retryDelay == 160000 && c.failures == 6); // Retry indefinitely, never restart.
    c.stop(); c.failed(10); assert(!c.due(1000000));
    c.request(0xfffffff0u); c.begin(0xfffffff0u); c.failed(0xfffffff0u);
    assert(!c.due(4983)); assert(c.due(4984)); // millis() rollover.
    c.begin(0); c.connected(100);
    assert(c.failures == 1 && !c.pingDue(5099) && c.pingDue(5100));
    c.pingSent(5100, 42); c.pong(41);
    assert(c.awaitingPong && !c.pingDue(10100));
    assert(!c.pongExpired(20099) && c.pongExpired(20100));
    c.pong(42); assert(!c.awaitingPong && c.pingDue(20100));
    c.pingSent(0xfffffff0u, 43); assert(c.pongExpired(14984));
    c.failed(15000); assert(!c.awaitingPong);

    Connection flapping;
    flapping.request(0);
    for (unsigned attempt = 0; attempt < 8; ++attempt) {
        flapping.begin(0); flapping.connected(10); flapping.failed(100);
    }
    assert(flapping.retryDelay == 160000);
    flapping.begin(0); flapping.connected(0xfffffff0u); flapping.failed(59984);
    assert(flapping.retryDelay == 5000); // Reset only after 60 seconds, including rollover.

    Deliveries d;
    std::string id(64, 'a'), id2(64, 'b');
    assert(d.add("short", 0, Completion::Response) == -1);
    int slot = d.add(id.c_str(), 0xfffffff0u, Completion::SignedEvent);
    assert(slot == 0 && d.find(id2.c_str()) == -1);
    assert(d.add(id.c_str(), 0, Completion::Response) == -1);
    assert(!d.expired(slot, 29983) && d.expired(slot, 29984));
    d.remove(slot); assert(d.find(id.c_str()) == -1);
    for (size_t i = 0; i < d.CAPACITY; ++i) {
        std::string next(64, char('a' + i)); assert(d.add(next.c_str(), 0, Completion::Response) >= 0);
    }
    assert(d.full() && d.add(std::string(64,'z').c_str(), 0, Completion::Response) == -1);
    assert(d.clear() && !d.full() && !d.clear());

    Fragments f;
    const uint8_t part[] = {'a', 0, 'b'};
    assert(!f.append(part, 3, 0)); // Orphan continuation.
    assert(f.start(0) && f.append(part, 3, 1) && f.append(part, 3, 2));
    assert(f.size == 6 && memcmp(f.data(), "a\0ba\0b", 6) == 0);
    assert(!f.start(3) && !f.active); // Overlapping messages discard partial data.
    assert(f.start(0)); std::string maximum(MAX_MESSAGE, 'x');
    assert(f.append(reinterpret_cast<const uint8_t*>(maximum.data()), maximum.size(), 1));
    assert(f.size == MAX_MESSAGE && !f.append(part, 1, 2));
    assert(!f.active && f.size == 0 && !f.data());
    assert(f.start(0xfffffff0u) && !f.expired(29983) && f.expired(29984));
    assert(!f.append(part, 1, 29984) && !f.active);
    assert(f.start(0) && !f.append(nullptr, 1, 0));
    assert(f.start(0) && f.append(nullptr, 0, 0)); f.reset();

    char extracted[65];
    std::string wire = "[\"EVENT\",{\"id\":\"" + id + "\",\"content\":\"" + std::string(90000, 'x') + "\"}]";
    assert(outgoingId(wire.c_str(), wire.size(), extracted) && id == extracted);
    assert(!outgoingId("[]", 2, extracted));
    DynamicJsonDocument doc(2048);
    for (const auto& acceptance : {std::string("true"), std::string("false")}) {
        std::string ok = "[\"OK\",\"" + id + "\"," + acceptance + ",\"reason\"]";
        assert(!nostr::json::parse(doc, ok.c_str(), ok.size(), 10000, 8192));
        assert(acknowledgement(doc));
        assert(f.start(0));
        for (size_t i = 0; i < ok.size(); ++i)
            assert(f.append(reinterpret_cast<const uint8_t*>(ok.data()+i), 1, 1));
        assert(!nostr::json::parse(doc, reinterpret_cast<const char*>(f.data()), f.size, 10000, 8192));
        assert(acknowledgement(doc)); f.reset();
    }
    for (const auto& bad : {"[\"OK\",\"short\",true,\"\"]", "[\"OK\",null,true,\"\"]", "{}"}) {
        assert(!deserializeJson(doc, bad)); assert(!acknowledgement(doc));
    }
    std::string bad = "[\"OK\",\"" + id + "\",\"true\",\"\"]";
    assert(!deserializeJson(doc, bad)); assert(!acknowledgement(doc));
    std::cout << "PASS: retry ownership/deadlines/rollover, pong matching, bounded ACK tracking, fragment recovery and protocol parsing\n";
}
