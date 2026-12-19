#include "crypto_worker.h"
#include "worker_session.h"
#include "relay_worker.h"
#include "signer_protocol.h"
#include "nip04_payload.h"
#include <atomic>
#include <time.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>

namespace CryptoWorker {
static QueueHandle_t requests = nullptr, results = nullptr;
static SingleFlight flight;
static std::atomic<bool> clearRequested{false};
static std::atomic<Keys*> nextKeys{nullptr};

void setKeys(std::unique_ptr<Keys> keys) {
    delete nextKeys.exchange(keys.release());
}

static bool execute(const Job& job, const Nostr::Key& user, Nostr::Text& result) {
    const char* target = job.target.c_str();
    const char* data = job.data.c_str();
    switch (job.operation) {
    case Operation::Sign:
        return SignerProtocol::sign(user, job.event.as<JsonObjectConst>(), result);
    case Operation::Nip04Encrypt:
        return Nostr::Nip04::encrypt(user, target, data, result);
    case Operation::Nip04Decrypt:
        return SignerProtocol::decryptLegacy(user, target, data, result);
    case Operation::Nip44Encrypt:
        return Nostr::Nip44::encrypt(user, target, data, result);
    case Operation::Nip44Decrypt:
        return Nostr::Nip44::decrypt(user, target, data, result);
    case Operation::Reply:
    case Operation::ErrorReply:
        return !job.data.isEmpty() && result.assign(data);
    default:
        return false;
    }
}

static bool process(Job& job, const Keys& keys) {
    const char* peer = job.peer.c_str();
    if (job.operation == Operation::DecryptRequest) {
        job.legacy = job.data.indexOf("?iv=") >= 0;
        return job.legacy
            ? SignerProtocol::decryptLegacy(keys.device, peer, job.data.c_str(), job.output)
            : Nostr::Nip44::decrypt(keys.device, peer, job.data.c_str(), job.output);
    }

    Nostr::Text result, json;
    const bool ok = execute(job, keys.user, result);
    if (!SignerProtocol::response(job.requestId.c_str(), ok ? result.c_str() : "Crypto operation failed",
                                  !ok || job.operation == Operation::ErrorReply, json)) return false;
    result.reset();
    if (!ok) {
        job.rejected = true;
        job.completion = Relay::Completion::Response;
    }
    // Match the request envelope independently of the requested RPC method.
    // V2 supports extended NIP-44 lengths. Enforce the signed wire budget
    // after applying padding, Base64 and JSON escaping.
    const auto wrap = [&]() {
        return job.generation == RelayWorker::generation() &&
               SignerProtocol::wrap(keys.device, peer, time(nullptr), json.c_str(), job.legacy, job.output);
    };
    if (json.size() <= Relay::MAX_EVENT && wrap()) return true;
    if (json.size() <= 65535) return false;
    job.rejected = true;
    job.completion = Relay::Completion::Response;
    return SignerProtocol::response(job.requestId.c_str(), "Response too large", true, json) && wrap();
}

static void run(void*) {
    std::unique_ptr<Keys> keys;
    for (;;) {
        Job* job = nullptr;
        xQueueReceive(requests, &job, pdMS_TO_TICKS(50));
        if (Keys* update = nextKeys.exchange(nullptr)) keys.reset(update);
        if (keys) {
            if (clearRequested.exchange(false)) {
                keys->device.clearPeerCache();
                keys->user.clearPeerCache();
            }
            keys->device.prunePeerCache();
            keys->user.prunePeerCache();
        }
        if (!job) continue;
        if (keys && job->identity == keys->identity && job->generation == RelayWorker::generation())
            job->success = process(*job, *keys);
        job->data = String();
        job->event = DynamicJsonDocument(0);
        if (xQueueSend(results, &job, 0) != pdTRUE) { delete job; flight.release(); }
        taskYIELD();
    }
}
bool init() {
    if (requests) return true;
    requests = xQueueCreate(1, sizeof(Job*)); results = xQueueCreate(1, sizeof(Job*));
    if (!requests || !results || xTaskCreatePinnedToCore(run, "signer-crypto", 16384, nullptr, 1, nullptr, 0) != pdPASS) {
        if (requests) vQueueDelete(requests);
        if (results) vQueueDelete(results);
        requests = results = nullptr;
        return false;
    }
    return true;
}
bool submit(Job* job) {
    if (!requests || !flight.acquire()) return false;
    if (xQueueSend(requests, &job, 0) == pdTRUE) return true;
    flight.release(); return false;
}
Job* take() {
    Job* job = nullptr;
    if (results && xQueueReceive(results, &job, 0) == pdTRUE) flight.release();
    return job;
}
void invalidate() { clearRequested = true; }
}
