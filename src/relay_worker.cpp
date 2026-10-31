#include "relay_worker.h"
#include "relay_socket.h"
#include "worker_session.h"
#include "relay_protocol.h"
#include "bounded_json.h"
#include <atomic>
#include <memory>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
namespace RelayWorker {
struct Config { String url, publicKey; uint32_t revision = 0; };
struct Outgoing { String wire; Relay::Completion completion; uint32_t generation; };
static std::atomic<Config*> nextConfig{nullptr};
static WorkerSession session;
static std::atomic<bool> dropped{false};
static std::atomic<unsigned> pendingCount{0};
static QueueHandle_t incoming = nullptr, outgoing = nullptr;
// Everything below is owned exclusively by the relay task.
static RelaySocket socket;
static Relay::Connection connection;
static Relay::Deliveries deliveries;
static Relay::Fragments fragments;
static DynamicJsonDocument doc(0);
static const char* failure = nullptr;
static bool closing = false;
static Config* config = nullptr;
static void emit(Event* event) {
    if (!event) { dropped = true; return; }
    if (xQueueSend(incoming, &event, 0) != pdTRUE) {
        delete event; dropped = true;
        // Overload must invalidate the subscription, never silently consume requests.
        failure="Relay request queue full; reconnect and retry";
        session.closed();
    }
}
static void error(const char* text, Relay::Completion completion = Relay::Completion::Response) {
    auto* event = new (std::nothrow) Event;
    if (event) { event->data = text; event->completion = completion; }
    emit(event);
}
static void close() {
    session.closed();
    closing = true; socket.closeTransport(); closing = false;
    fragments.reset();
    bool signedPending = false;
    for (const auto& entry : deliveries.entries)
        signedPending |= entry.id[0] && entry.completion == Relay::Completion::SignedEvent;
    if (deliveries.clear()) error("Response delivery unknown; connection lost",
        signedPending ? Relay::Completion::SignedEvent : Relay::Completion::Response);
    pendingCount = 0;
    failure = nullptr;
}
static void message(const uint8_t* data, size_t length) {
    if (failure || !session.available() || !session.wanted()) return;
    const uint32_t frameGeneration = session.generation();
    if (nostr::json::parse(doc, reinterpret_cast<const char*>(data), length,
            nostr::json::MAX_ENVELOPE_BYTES, nostr::json::MAX_ENVELOPE_CAPACITY)) return;
    if (Relay::acknowledgement(doc)) {
        int slot = deliveries.find(doc[1]);
        if (slot < 0) return;
        auto* event = new (std::nothrow) Event;
        if (event) {
            event->type = Event::Ack; event->generation = frameGeneration;
            event->accepted = doc[2]; event->completion = deliveries.entries[slot].completion;
        }
        deliveries.remove(slot); pendingCount.fetch_sub(1); emit(event); return;
    }
    if (!doc.is<JsonArray>() || !doc[0].is<const char*>()) return;
    if (doc[0].as<JsonString>().size() == 6 && strcmp(doc[0], "CLOSED") == 0 &&
        doc.size() == 3 && doc[1].is<const char*>() && doc[1].as<JsonString>().size() == 6 && strcmp(doc[1], "signer") == 0) {
        failure = "Relay closed signer subscription"; return;
    }
    if (!nostr::json::isSigningEnvelope(doc) || doc[1].as<JsonString>().size() != 6 || strcmp(doc[1], "signer") != 0) return;
    auto* event = new (std::nothrow) Event;
    if (event) {
        event->type = Event::Request; event->generation = frameGeneration;
#ifdef SIGNER_HARDWARE_TEST
        Serial.println("TEST,relay_request");
#endif
        event->received=millis();
        // Preserve all signed fields for authentication on the crypto task.
        serializeJson(doc[2],event->data);
    }
    emit(event);
}
static void socketEvent(WStype_t type, uint8_t* data, size_t length) {
    if (closing || !config || !session.permits(config->revision)) return;
    switch (type) {
    case WStype_CONNECTED: {
        connection.connected(millis()); session.connected(config->revision);
        String subscription = "[\"REQ\",\"signer\",{\"kinds\":[24133],\"#p\":[\"" + config->publicKey + "\"],\"limit\":0}]";
        if (!socket.sendTXT(subscription)) failure = "Subscription send failed";
        break;
    }
    case WStype_DISCONNECTED: case WStype_ERROR: failure = "Relay connection lost"; session.closed(); break;
    case WStype_TEXT:
        if (fragments.active) failure = "Overlapping relay messages";
        else message(data, length);
        break;
    case WStype_FRAGMENT_TEXT_START:
        if (!fragments.start(millis()) || !fragments.append(data, length, millis())) failure = "Invalid relay fragment";
        break;
    case WStype_FRAGMENT: case WStype_FRAGMENT_FIN:
        if (!fragments.append(data, length, millis())) failure = "Invalid relay fragment";
        else if (type == WStype_FRAGMENT_FIN) { message(fragments.data(), fragments.size); fragments.reset(); }
        break;
    case WStype_BIN: case WStype_FRAGMENT_BIN_START: failure = "Unsupported binary relay message"; break;
    case WStype_PONG:
        if (length == 4) { uint32_t token; memcpy(&token, data, 4); connection.pong(token); }
        break;
    default: break;
    }
}
static void run(void*) {
    uint32_t observedAvailability = 0;
    for (;;) {
        if (Config* update = nextConfig.exchange(nullptr)) {
            close(); delete config; config = update;
            connection.stop(); if (session.wanted()) connection.request(millis());
        }
        // Remember even outages that begin and end while TLS/poll is blocked.
        uint32_t availability = session.availabilityRevision();
        if (availability != observedAvailability) {
            observedAvailability = availability;
            if (connection.phase == Relay::Connection::Connecting || connection.phase == Relay::Connection::Connected) {
                close(); connection.failed(millis());
            }
        }
        if (!session.wanted() || !session.available()) {
            if (connection.phase == Relay::Connection::Connecting || connection.phase == Relay::Connection::Connected) {
                close(); connection.failed(millis());
            }
            if (!session.wanted()) connection.stop();
        } else if (config) {
            uint32_t now = millis();
            if (connection.due(now)) {
                close();
                String host = config->url; host.replace("wss://", ""); host.replace("ws://", "");
                socket.beginSSL(host.c_str(), 443, "/"); socket.onEvent(socketEvent);
                connection.begin(now); socket.attempt();
            } else if (connection.phase == Relay::Connection::Connecting || connection.phase == Relay::Connection::Connected) socket.poll();
            now = millis();
            if (connection.connectExpired(now)) failure = "Relay connection deadline exceeded";
            if (connection.pongExpired(now)) failure = "Relay pong deadline exceeded";
            if (fragments.expired(now)) failure = "Relay fragment deadline exceeded";
            if (!failure && connection.pingDue(now)) {
                uint32_t token = esp_random(); connection.pingSent(now, token);
                if (!socket.sendPing(reinterpret_cast<uint8_t*>(&token), 4)) failure = "Relay ping failed";
            }
            for (size_t i = 0; i < Relay::Deliveries::CAPACITY; ++i) if (deliveries.expired(i, now)) {
                auto completion = deliveries.entries[i].completion;
                deliveries.remove(i); pendingCount.fetch_sub(1);
                error("Response delivery unknown; no relay acknowledgement", completion);
            }
            if (failure) { error(failure); close(); connection.failed(millis()); }
        }
        Outgoing* raw = nullptr;
        if (xQueueReceive(outgoing, &raw, 0) == pdTRUE) {
            std::unique_ptr<Outgoing> item(raw);
            if (item->generation == session.generation() && connected()) {
                char id[65];
                int slot = Relay::outgoingId(item->wire.c_str(), item->wire.length(), id)
                    ? deliveries.add(id, millis(), item->completion) : -1;
                if (slot < 0) error("Response not sent; relay busy", item->completion);
                else {
                    pendingCount.fetch_add(1);
                    if (!socket.sendTXT(item->wire)) {
                        deliveries.remove(slot); pendingCount.fetch_sub(1);
                        error("Response delivery unknown; send failed", item->completion); failure = "Send failed";
                    }
                }
            } else error("Connection changed; response cancelled", item->completion);
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}
bool init() {
    if (incoming) return true;
    incoming = xQueueCreate(4, sizeof(Event*)); outgoing = xQueueCreate(2, sizeof(Outgoing*));
    if (!incoming || !outgoing || xTaskCreatePinnedToCore(run, "signer-relay", 12288, nullptr, 1, nullptr, 0) != pdPASS) {
        if (incoming) vQueueDelete(incoming); if (outgoing) vQueueDelete(outgoing);
        incoming = outgoing = nullptr; return false;
    }
    return true;
}
void connect(const String& url, const String& publicKey) {
    if (!incoming || session.wanted()) return;
    Config* value = new (std::nothrow) Config;
    if (value) { value->url = url; value->publicKey = publicKey; }
    if (!value) { dropped = true; return; }
    value->revision = session.request();
    delete nextConfig.exchange(value);
}
void stop() { session.stop(); }
void setAvailable(bool value) { session.available(value); }
void invalidate() { session.invalidate(); }
uint32_t generation() { return session.generation(); }
bool connected() { return session.connected(); }
bool wanted() { return session.wanted(); }
bool ready() { return connected() && pendingCount < Relay::Deliveries::CAPACITY; }
bool send(String& wire, Relay::Completion completion, uint32_t generation) {
    if (!outgoing || !ready() || wire.length() > Relay::MAX_MESSAGE) return false;
    auto* item = new (std::nothrow) Outgoing;
    if (!item) return false;
    item->wire = std::move(wire); item->completion = completion; item->generation = generation;
    if (xQueueSend(outgoing, &item, 0) == pdTRUE) return true;
    delete item; return false;
}
Event* take() { Event* event = nullptr; if (incoming) xQueueReceive(incoming, &event, 0); return event; }
bool droppedEvents() { return dropped.exchange(false); }
}
