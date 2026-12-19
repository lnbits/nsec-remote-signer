#include "bounded_json.h"
#include "signer_protocol.h"
#include "config_portal.h"
#ifdef TEST_MBEDTLS
#include "nip04_payload.h"
#endif
#include <cassert>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

using namespace Nostr;
static Key user, device, peer;
static Relay::RequestHistory history;
static unsigned receipts = 0;
static Delivery outcome;
static std::string author, ciphertext;

static void relaySettings() {
    RelayPool pool;
    assert(Relay::load(pool, nullptr, nullptr));
    assert(pool.count() == 2);
    assert(Relay::json(pool) == R"(["wss://nrs.primal.net","wss://relay.nip46.com"])");
    assert(Relay::load(pool, nullptr, "ws://relay.nostrconnect.com/") && pool.count() == 2);
    assert(Relay::load(pool, nullptr, "custom.example/path") && pool.count() == 1);
    assert(!strcmp(pool.url(0), "wss://custom.example/path"));
    const std::string special = R"(wss://other.example:8443/path?a=1&b=+%20"<>)";
    assert(Relay::add(pool, special.c_str(), special.size()));
    auto stored = Relay::json(pool);
    RelayPool restored;
    assert(Relay::load(restored, stored.c_str(), "old.example") && Relay::json(restored) == stored);
    assert(!Relay::load(restored, "[]", nullptr));
    assert(!Relay::load(restored, R"(["wss://a","wss://A/"])", nullptr));
    assert(!Relay::load(restored, R"(["wss://a","ws://b"])", nullptr));
    assert(!Relay::load(restored, R"(["wss://a","wss://b\u0000evil"])", nullptr));
    assert(!Relay::load(restored, R"(["wss://a","wss://b","wss://c","wss://d"])", nullptr));
    assert(!Relay::load(restored, R"(["wss://a",1])", nullptr));
    assert(Relay::json(restored) == stored);
    const std::string secret(64, 'b');
    const std::string uri = Relay::bunker(pool, device.publicKey(), secret.c_str());
    assert(uri == std::string("bunker://") + device.publicKey() +
        "?relay=wss://custom.example/path&relay=wss://other.example:8443/path%3Fa%3D1%26b%3D%2B%2520%22%3C%3E&secret=" + secret);
    assert(Relay::bunker(pool, "", secret.c_str()).empty());
    for (bool saved : {true, false}) {
        const auto html = ConfigPortal::page(pool, user.publicKey(), uri.c_str(),
            saved ? ConfigPortal::Page::Saved : ConfigPortal::Page::Edit);
        assert(html.find("charset=\"utf-8\"") != std::string::npos && html.find("Loading...") == std::string::npos);
        assert(html.find("a=1&amp;b=+%20&quot;&lt;&gt;") != std::string::npos);
        assert(html.find("&amp;relay=wss://") != std::string::npos);
        assert(html.find(special) == std::string::npos);
        assert((html.find("name=\"relay_url_3\"") != std::string::npos) == !saved);
        assert((html.find("/?defaults=1") != std::string::npos) == !saved);
    }
    const auto preview = ConfigPortal::page(pool, user.publicKey(), uri.c_str(), ConfigPortal::Page::Defaults);
    for (auto url : Relay::DEFAULTS)
        assert(preview.find(std::string("value=\"") + url + "\"") != std::string::npos);
    assert(preview.find("custom.example") == std::string::npos && preview.find(secret) == std::string::npos);
    assert(Relay::json(pool) == stored);
    assert(pool.primary("wss://third.example") && pool.count() == 3);
    assert(Relay::load(restored, Relay::json(pool).c_str(), nullptr) && restored.count() == 3);
    Config config(Profile::Psram);
    Client client;
    assert(client.begin(restored, config));
    client.end();
}

static void groupReceipts() {
    Relay::Receipts group;
    Stats stats;
    stats.pendingResults = 1;
    stats.liveTx = 1000;
    group.begin(0);
    group.record(Delivery::Rejected, 10);
    assert(!group.cancelPending(stats, 50));
    group.record(Delivery::Accepted, 100);
    group.record(Delivery::NotSent, 101);
    assert(group.result == Delivery::Accepted && !group.cancelPending(stats, 102));
    assert(group.cancelPending(stats, 1600));
    stats.liveTx = 0;
    assert(group.cancelPending(stats, 102));
    group.begin(100);
    group.record(Delivery::DeliveryUnknown, 110);
    group.record(Delivery::Rejected, 120);
    assert(group.result == Delivery::DeliveryUnknown && group.cancelPending(stats, 30100));
    group.begin(0);
    group.record(Delivery::Rejected, 150);
    group.record(Delivery::NotSent, 170);
    assert(group.result == Delivery::Rejected);
}

static void received(const Event& request, const char*) {
    if (!history.accept(request, device.publicKey(), time(nullptr))) return;
    assert(ciphertext.empty());
    author = request.pubkey;
    ciphertext = request.content;
}

static void delivered(const char*, const char*, Delivery status, const char*, Copy copy) {
    assert(copy == Copy::Public);
    outcome = status;
    ++receipts;
}

static void admission() {
    constexpr uint64_t now = 1700000000;
    auto filter = Relay::requests(device.publicKey());
    assert(filter.kind == 24133 && filter.limit == 0 && filter.tag == 'p');
    assert(!strcmp(filter.tagValue, device.publicKey()));
    const char* recipient[] = {"p", device.publicKey(), nullptr};
    Tag tags[] = {recipient, nullptr};
    Event e;
    std::string id(64, 'a');
    e.tags = tags;
    e.id = id.c_str();
    e.content = "encrypted";
    e.kind = 24133;
    e.createdAt = now;
    assert(!history.accept(e, peer.publicKey(), now));
    assert(!history.accept(e, device.publicKey(), 0));
    assert(!history.accept(e, device.publicKey(), now + 301));
    assert(!history.accept(e, device.publicKey(), now - 61));
    assert(history.accept(e, device.publicKey(), now));
    assert(!history.accept(e, device.publicKey(), now));
    assert(Relay::fresh(now - 300, now) && Relay::fresh(now + 60, now));
    e.kind = 1;
    e.id = peer.publicKey();
    assert(!history.accept(e, device.publicKey(), now));
}

static void roundTrip() {
    const char* relay = "wss://localhost:8383/signer?x=1&y=2";
    Config cfg(Profile::Psram);
    cfg.maxMessage = Relay::MAX_MESSAGE;
    Client client;
    assert(!client.begin("ws://localhost", cfg));
    assert(client.begin(relay, cfg));
    assert(client.stats().reservedRx == 3 * Relay::MAX_MESSAGE);
    assert(client.subscribe(Relay::requests(device.publicKey()), received));
    client.onDelivery(delivered);

    const std::string content(12000, 'x');
    const std::string note = R"({"kind":1,"created_at":1700000000,"tags":[["t","🚀"],["a","b","c"]],"content":")" +
                             content + R"(\n\"\\\t"})";
    DynamicJsonDocument doc(0);
    assert(!SignerProtocol::parse(doc, note.c_str(), note.size(), SignerProtocol::MAX_REQUEST_BYTES,
                                  SignerProtocol::MAX_REQUEST_CAPACITY));
    Text signedNote, response, envelope, plain;
    assert(SignerProtocol::sign(user, doc.as<JsonObjectConst>(), signedNote));
    assert(verifyEvent(signedNote.c_str(), signedNote.size()));
    assert(SignerProtocol::response("id-\"1", signedNote.c_str(), false, response));
    assert(SignerProtocol::wrap(device, peer.publicKey(), 1700000000, response.c_str(), false, envelope));
    assert(verifyEvent(envelope.c_str(), envelope.size()));
    DynamicJsonDocument decoded(65536);
    assert(!deserializeJson(decoded, envelope.c_str()));
    assert(decoded["kind"] == 24133 && decoded["pubkey"] == device.publicKey());
    assert(decoded["tags"][0][0] == "p" && decoded["tags"][0][1] == peer.publicKey());
    assert(!Nip44::decrypt(user, device.publicKey(), decoded["content"], plain));
    assert(Nip44::decrypt(peer, device.publicKey(), decoded["content"], plain));
    assert(!deserializeJson(decoded, plain.c_str()) && decoded["id"] == "id-\"1");
    assert(decoded["result"] == signedNote.c_str());
    assert(!deserializeJson(decoded, signedNote.c_str()));
    assert(decoded["pubkey"] == user.publicKey() && decoded["content"] == content + "\n\"\\\t");
    assert(decoded["tags"][0][1] == "🚀" && decoded["tags"][1][2] == "c");
    assert(SignerProtocol::response("1", "Denied", true, response));
    assert(!deserializeJson(decoded, response.c_str()) && decoded["error"] == "Denied" && !decoded.containsKey("result"));

    assert(client.publish(envelope.c_str(), relay));
    assert(!client.publish(envelope.c_str(), relay) && client.stats().pendingResults == 1);
    client.cancel();
    assert(receipts == 1 && outcome == Delivery::NotSent && !client.stats().pendingResults);
    char* start = strstr(envelope.data(), "\"content\":\"");
    assert(start);
    start[11] = start[11] == 'a' ? 'b' : 'a';
    assert(!client.publish(envelope.c_str(), relay));
    assert(!verifyEvent(envelope.c_str(), envelope.size()));
    client.end();

#ifdef TEST_MBEDTLS
    for (const char* message : {"", "hello", "0123456789abcdef", content.c_str()}) {
        Text cipher;
        assert(Nip04::encrypt(user, peer.publicKey(), message, cipher));
        assert(SignerProtocol::decryptLegacy(peer, user.publicKey(), cipher.c_str(), plain));
        assert(plain && !strcmp(plain.c_str(), message));
    }
    assert(!SignerProtocol::decryptLegacy(peer, user.publicKey(), "bad?iv=bad", plain));
    assert(!plain);
#endif
}

// Optional WSS exchange with nostr-tools. Process the copied ciphertext only
// after loop() returns, then sign and publish outside the callback.
static void interop(const char* pemFile, const char* relay) {
    std::ifstream file(pemFile);
    std::string pem((std::istreambuf_iterator<char>(file)), {});
    Config cfg(Profile::Psram);
    cfg.caCertificate = pem.c_str();
    cfg.maxMessage = Relay::MAX_MESSAGE;
    cfg.timeoutMs = 2000;
    Client client;
    assert(client.begin(relay, cfg));
    client.onDelivery(delivered);
    assert(client.subscribe(Relay::requests(device.publicKey()), received));
    receipts = 0;
    unsigned sent = 0;
    const auto start = std::chrono::steady_clock::now();
    while (receipts < 3) {
        assert(std::chrono::steady_clock::now() - start < std::chrono::seconds(12));
        client.loop();
        if (!ciphertext.empty()) {
            assert(author == peer.publicKey() && sent == receipts);
            Text plain, signedNote, reply, event;
            assert(Nip44::decrypt(device, author.c_str(), ciphertext.c_str(), plain));
            ciphertext.clear();
            DynamicJsonDocument request(0), params(0);
            assert(!SignerProtocol::parse(request, plain.c_str(), plain.size(), SignerProtocol::MAX_REQUEST_BYTES,
                                          SignerProtocol::MAX_REQUEST_CAPACITY) && request["method"] == "sign_event");
            JsonString payload = request["params"][0].as<JsonString>();
            assert(!SignerProtocol::parse(params, payload.c_str(), payload.size(), SignerProtocol::MAX_REQUEST_BYTES,
                                          SignerProtocol::MAX_REQUEST_CAPACITY));
            assert(SignerProtocol::sign(user, params.as<JsonObjectConst>(), signedNote));
            assert(SignerProtocol::response(request["id"], signedNote.c_str(), false, reply));
            assert(SignerProtocol::wrap(device, author.c_str(), time(nullptr), reply.c_str(), false, event));
            assert(client.publish(event.c_str(), relay));
            ++sent;
        }
        if (receipts == 1) assert(outcome == Delivery::Accepted);
        if (receipts == 2) assert(outcome == Delivery::Rejected);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(sent == 3 && outcome == Delivery::DeliveryUnknown && client.stats().invalid >= 2);
    std::cout << "PASS: WSS exchange, fragmentation, invalid events, acceptance, rejection and lost OK\n";
}

// One request is mirrored by both relays, followed by a request on only the
// surviving relay. Both responses have to work with one client/publish slot.
static void pooledInterop(const char* pemFile, const char* first, const char* second) {
    std::ifstream file(pemFile);
    std::string pem((std::istreambuf_iterator<char>(file)), {});
    RelayPool pool;
    assert(pool.primary(first) && pool.primary(second));
    Config cfg(Profile::Psram);
    cfg.caCertificate = pem.c_str();
    Client client;
    assert(client.begin(pool, cfg));
    assert(client.subscribe(Relay::requests(device.publicKey()), received));
    static Relay::Receipts group;
    static uint32_t now;
    client.onDelivery([](const char*, const char*, Delivery result, const char*, Copy) {
        group.record(result, now);
    });
    const auto start = std::chrono::steady_clock::now();
    unsigned published = 0, accepted = 0;
    while (accepted < 2) {
        now = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        assert(now < 10000);
        client.loop();
        if (group.cancelPending(client.stats(), now)) client.cancel();
        if (published > accepted && !client.stats().pendingResults) {
            assert(group.result == Delivery::Accepted);
            ++accepted;
        }
        if (ciphertext.empty() || published != accepted) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        Text plain, reply, event;
        assert(author == peer.publicKey() && Nip44::decrypt(device, author.c_str(), ciphertext.c_str(), plain));
        ciphertext.clear();
        StaticJsonDocument<256> rpc;
        assert(!deserializeJson(rpc, plain.c_str()) && rpc["method"] == "switch_relays");
        assert(SignerProtocol::response(rpc["id"], Relay::json(pool).c_str(), false, reply));
        assert(SignerProtocol::wrap(device, author.c_str(), time(nullptr), reply.c_str(), false, event));
        group.begin(now);
        assert(client.publish(event.c_str()) && client.stats().pendingResults == 2);
        ++published;
    }
    assert(client.stats().duplicates >= 1 && published == 2);
    std::cout << "PASS: two WSS relays, duplicate request, mixed OKs and relay outage\n";
}

int main(int argc, char** argv) {
    const std::string prefix(63, '0');
    assert(user.load((prefix + "1").c_str()) && device.load((prefix + "2").c_str()) &&
           peer.load((prefix + "3").c_str()));
    admission();
    relaySettings();
    groupReceipts();
    roundTrip();
    std::cout << "PASS: relay migration, validation, portal escaping, bunker parameters and pooled receipts\n";
    std::cout << "PASS: NIP-46 filtering, freshness, replays, signed event, encrypted reply and cancellation\n";
    if (argc == 3) interop(argv[1], argv[2]);
    if (argc == 4) pooledInterop(argv[1], argv[2], argv[3]);
}
