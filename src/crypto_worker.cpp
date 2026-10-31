#include "crypto_worker.h"
#include "worker_session.h"
#include "relay_worker.h"
#include <time.h>
#include "crypto_cache.h"
#include "nostr.h"
#include "nip44/nip44.h"
#include "json_writer.h"
#include "event_auth.h"
#include <atomic>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
namespace CryptoWorker {
static QueueHandle_t requests = nullptr, results = nullptr;
static SingleFlight flight;
static std::atomic<bool> clearRequested{false};
Job::~Job() {
    for (String* key : {&devicePrivate, &userPrivate})
        if (key->length()) nostr::crypto::wipe(&(*key)[0], key->length());
}
static void run(void*) {
    String recent[32];size_t next=0;uint32_t replayGeneration=0;
    for (;;) {
        if (clearRequested.exchange(false)) nostr::crypto::clearCaches();
        nostr::crypto::expireCaches();
        Job* job = nullptr;
        if (xQueueReceive(requests, &job, pdMS_TO_TICKS(50)) != pdTRUE) continue;
        if (clearRequested.exchange(false)) nostr::crypto::clearCaches();
        String result;
        if (job->generation == RelayWorker::generation()) switch (job->operation) {
        case Operation::DecryptRequest: {
            String cipher,id,peer;
            bool authenticated=nostr::authenticateRequest(job->data,job->devicePublic,time(nullptr),peer,cipher,id);
#ifdef SIGNER_HARDWARE_TEST
            Serial.printf("TEST,request_auth,%d,%u\n",authenticated,unsigned(time(nullptr)));
#endif
            if(!authenticated)break;
            if(replayGeneration!=job->generation) {for(auto& value:recent)value="";next=0;replayGeneration=job->generation;}
            bool replay=false;for(const auto& value:recent)replay|=value==id;
            if(replay)break;
            recent[next++%32]=id;job->peer=peer;job->data=std::move(cipher);
            job->output = job->data.indexOf("?iv=") >= 0
                ? nostr::decryptNip04Ciphertext(job->data, job->devicePrivate, job->peer)
                : executeDecryptMessageNip44(job->data, job->devicePrivate, job->peer);
            job->success = !job->output.isEmpty();
            break;
        }
        case Operation::Sign:
            result = nostr::getNote(job->userPrivate.c_str(), job->userPublic.c_str(),
                job->timestamp, job->data, job->kind, job->tags);
            break;
        case Operation::Nip04Encrypt:
            result = nostr::getCipherText(job->userPrivate.c_str(), job->target.c_str(), job->data); break;
        case Operation::Nip04Decrypt:
            result = nostr::decryptNip04Ciphertext(job->data, job->userPrivate, job->target); break;
        case Operation::Nip44Encrypt:
            result = executeEncryptMessageNip44(job->data, job->userPrivate, job->target); break;
        case Operation::Nip44Decrypt:
            result = executeDecryptMessageNip44(job->data, job->userPrivate, job->target); break;
        case Operation::Reply: case Operation::ErrorReply: result = job->data; break;
        }
        if (job->generation == RelayWorker::generation() && job->operation != Operation::DecryptRequest) {
            String response = nostr::responseJson(job->requestId, result);
            bool failed=result.isEmpty() && job->operation!=Operation::Nip04Decrypt;
            if(failed || job->operation==Operation::ErrorReply) {
                if(failed){job->rejected=true;job->completion=Relay::Completion::Response;}
                StaticJsonDocument<128> error; error["id"]=job->requestId.c_str();
                error["error"]=failed?"Crypto operation failed":result.c_str();
                response=nostr::writeJson(error);
            }
            bool nip04 = job->operation == Operation::Nip04Encrypt || job->operation == Operation::Nip04Decrypt;
            if(!nip04 && response.length()>65535) {
                StaticJsonDocument<128> error;error["id"]=job->requestId.c_str();error["error"]="Response exceeds NIP-44 limit";
                response=nostr::writeJson(error);job->rejected=true;job->completion=Relay::Completion::Response;
            }
            if (!response.isEmpty()) job->output = nostr::getEncryptedDm(job->devicePrivate.c_str(),
                job->devicePublic.c_str(), job->peer.c_str(), 24133, time(nullptr), response, nip04 ? "nip04" : "nip44");
            job->success = !job->output.isEmpty();
        }
        // Release input payloads and secret snapshots before publishing results.
        for (String* key : {&job->devicePrivate, &job->userPrivate}) {
            if (key->length()) nostr::crypto::wipe(&(*key)[0], key->length());
            *key = String();
        }
        job->data = String(); job->tags = String();
        if (xQueueSend(results, &job, 0) != pdTRUE) { delete job; flight.release(); }
        taskYIELD();
    }
}
bool init() {
    if (requests) return true;
    requests = xQueueCreate(1, sizeof(Job*)); results = xQueueCreate(1, sizeof(Job*));
    if (!requests || !results || xTaskCreatePinnedToCore(run, "signer-crypto", 16384, nullptr, 1, nullptr, 0) != pdPASS) {
        if (requests) vQueueDelete(requests); if (results) vQueueDelete(results);
        requests = results = nullptr; return false;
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
