#include "relay_worker.h"
#include "signer_relays.h"
#include "worker_session.h"
#include <atomic>
#include <memory>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

namespace RelayWorker {
struct Config { Nostr::RelayPool relays; String publicKey; uint32_t revision = 0; };
struct Outgoing { Nostr::Text event; Relay::Completion completion; uint32_t generation; };
static std::atomic<Config*> nextConfig{nullptr};
static WorkerSession session;
static std::atomic<bool> dropped{false}, publishing{false};
static std::atomic<unsigned> online{0};
static QueueHandle_t incoming = nullptr, outgoing = nullptr;

// Only this task calls the client. It never borrows either signing key.
static Nostr::Client client;
static std::unique_ptr<Config> config;
static Relay::RequestHistory history;
static bool started = false, restart = false;
static uint32_t publishGeneration = 0, pollGeneration = 0;
static Relay::Completion completion = Relay::Completion::Response;
static Relay::Receipts receipts;
static bool subscriptionClosed[Relay::MAX_RELAYS]{};

static void emit(Event* event) {
    if (!event || xQueueSend(incoming, &event, 0) != pdTRUE) {
        delete event;
        dropped = true;
        session.closed();
        restart = true;
    }
}

static void error(const char* text, Relay::Completion kind = Relay::Completion::Response) {
    auto* event = new (std::nothrow) Event;
    if (event) { event->data = text; event->completion = kind; }
    emit(event);
}

static void onRequest(const Nostr::Event& request, const char*) {
    if (restart || pollGeneration != session.generation() || !session.permits(config->revision) ||
        !history.accept(request, config->publicKey.c_str(), time(nullptr))) return;
    // All strings in a v2 callback are borrowed until it returns.
    auto* event = new (std::nothrow) Event;
    if (event) {
        event->type = Event::Request;
        event->generation = pollGeneration;
        event->received = millis();
        event->createdAt = request.createdAt;
        event->peer = request.pubkey;
        event->data = request.content;
        if (event->peer.length() != 64 || event->data.length() != strlen(request.content)) {
            delete event;
            event = nullptr;
        }
    }
#ifdef SIGNER_HARDWARE_TEST
    Serial.println("TEST,relay_request");
#endif
    emit(event);
}

static void onDelivery(const char*, const char*, Nostr::Delivery result, const char*, Nostr::Copy) {
    receipts.record(result, millis());
    if (client.stats().pendingResults) return;
    if (publishGeneration != session.generation()) {
        publishing = false;
        return;
    }
    result = receipts.result;
    if (result == Nostr::Delivery::DeliveryUnknown) {
        error("Response delivery unknown", completion);
    } else if (result == Nostr::Delivery::NotSent) {
        error("Response not sent", completion);
    } else {
        auto* event = new (std::nothrow) Event;
        if (event) {
            event->type = Event::Ack;
            event->generation = publishGeneration;
            event->completion = completion;
            event->accepted = result == Nostr::Delivery::Accepted;
        }
        emit(event);
    }
    publishing = false;
}

static void onError(Nostr::Error code, const char* relay) {
    switch (code) {
    case Nostr::Error::Disconnected:
    case Nostr::Error::Closed:
        // CLOSED leaves a live socket without a subscription. Disconnected
        // sockets will be resubscribed by v2. Keep other relays operational.
        for (unsigned i = 0; relay && i < config->relays.count(); ++i)
            if (!strcmp(config->relays.url(i), relay))
                subscriptionClosed[i] = code == Nostr::Error::Closed;
        break;
    case Nostr::Error::Oversize:
    case Nostr::Error::PoolFull:
    case Nostr::Error::Allocation:
        error("Relay message exceeds available memory");
        break;
    default:
        break; // No raw relay payloads or remote error strings on the display.
    }
}

static void close() {
    if (session.connected()) session.closed();
    if (started) {
        client.cancel();
        client.end();
        started = false;
    }
    online = 0;
    memset(subscriptionClosed, 0, sizeof(subscriptionClosed));
    restart = false;
}

static bool begin() {
    Nostr::Config settings(Nostr::Profile::Psram);
    settings.maxMessage = Relay::MAX_MESSAGE;
    settings.timeoutMs = 30000;
    if (!client.begin(config->relays, settings)) return false;
    client.onError(onError);
    client.onDelivery(onDelivery);
    if (!client.subscribe(Relay::requests(config->publicKey.c_str()), onRequest)) {
        client.end();
        return false;
    }
    return true;
}

static void run(void*) {
    uint32_t observedAvailability = 0, retryAt = 0;
    for (;;) {
        if (Config* update = nextConfig.exchange(nullptr)) {
            close();
            config.reset(update);
            retryAt = millis();
        }
        // Also catch an outage that began and ended during a TLS call.
        const uint32_t availability = session.availabilityRevision();
        if (availability != observedAvailability) {
            observedAvailability = availability;
            close();
            retryAt = millis();
        }
        if (!config || !session.permits(config->revision)) {
            close();
        } else {
            if (!started && int32_t(millis() - retryAt) >= 0) {
                started = begin();
                if (!started) {
                    error("Cannot start relay. Check URL and memory.");
                    retryAt = millis() + 5000;
                }
            }
            if (started) {
                pollGeneration = session.generation();
                if (client.stats().pendingResults && publishGeneration != pollGeneration)
                    client.cancel();
                client.loop();
                if (receipts.cancelPending(client.stats(), millis())) client.cancel();
                unsigned blocked = 0;
                for (bool closed : subscriptionClosed) if (closed) ++blocked;
                const unsigned sockets = client.stats().connected;
                online = sockets > blocked ? sockets - blocked : 0;
                if (blocked == config->relays.count()) {
                    restart = true;
                    error("Relays closed signer subscription");
                }
                if (restart) {
                    close();
                    retryAt = millis() + 5000;
                } else if (online && availability == session.availabilityRevision()) {
                    session.connected(config->revision);
                } else if (session.connected()) {
                    session.closed();
                }
            }
        }

        Outgoing* raw = nullptr;
        if (xQueueReceive(outgoing, &raw, 0) == pdTRUE) {
            std::unique_ptr<Outgoing> item(raw);
            publishGeneration = item->generation;
            completion = item->completion;
            receipts.begin(millis());
            if (!connected() || publishGeneration != session.generation() ||
                !client.publish(item->event.c_str())) {
                error("Response not sent. Retry request.", completion);
                publishing = false;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

bool init() {
    if (incoming) return true;
    incoming = xQueueCreate(4, sizeof(Event*));
    outgoing = xQueueCreate(1, sizeof(Outgoing*));
    if (!incoming || !outgoing || xTaskCreatePinnedToCore(run, "signer-relay", 16384, nullptr, 1, nullptr, 0) != pdPASS) {
        if (incoming) vQueueDelete(incoming);
        if (outgoing) vQueueDelete(outgoing);
        incoming = outgoing = nullptr;
        return false;
    }
    return true;
}
void connect(const Nostr::RelayPool& relays, const String& publicKey) {
    if (!incoming || session.wanted() || !relays.count() || publicKey.length() != 64) return;
    Config* value = new (std::nothrow) Config;
    if (value) { value->relays = relays; value->publicKey = publicKey; }
    if (!value || value->publicKey != publicKey) {
        delete value;
        dropped = true;
        return;
    }
    value->revision = session.request();
    delete nextConfig.exchange(value);
}
void stop() { session.stop(); }
void setAvailable(bool value) { session.available(value); }
void invalidate() { session.invalidate(); }
uint32_t generation() { return session.generation(); }
bool connected() { return session.connected(); }
unsigned connectedCount() { return connected() ? online.load() : 0; }
bool wanted() { return session.wanted(); }
bool ready() { return connected() && !publishing; }
bool send(Nostr::Text& event, Relay::Completion kind, uint32_t generation) {
    if (!outgoing || !connected() || generation != session.generation() ||
        !event || event.size() > Relay::MAX_EVENT || publishing.exchange(true)) return false;
    auto* item = new (std::nothrow) Outgoing;
    if (item) {
        item->event = std::move(event);
        item->completion = kind;
        item->generation = generation;
        if (xQueueSend(outgoing, &item, 0) == pdTRUE) return true;
        delete item;
    }
    publishing = false;
    return false;
}
Event* take() {
    Event* event = nullptr;
    if (incoming) xQueueReceive(incoming, &event, 0);
    return event;
}
bool droppedEvents() { return dropped.exchange(false); }
}
