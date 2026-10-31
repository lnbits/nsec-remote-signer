#pragma once
#include <Arduino.h>
#include "relay_state.h"
namespace CryptoWorker {
enum class Operation { DecryptRequest, Sign, Nip04Encrypt, Nip04Decrypt, Nip44Encrypt, Nip44Decrypt, Reply, ErrorReply };
struct Job {
    Operation operation = Operation::DecryptRequest;
    uint32_t generation = 0, identity = 0, permission = 0;
    String devicePrivate, devicePublic, userPrivate, userPublic;
    String peer, requestId, data, target, tags;
    uint32_t timestamp = 0;
    uint16_t kind = 0;
    Relay::Completion completion = Relay::Completion::Response;
    String output;
    bool success = false, rejected = false;
    ~Job();
};
bool init();
bool submit(Job* job); // Takes ownership on success only; one outstanding job total.
Job* take(); // Caller owns completed result.
void invalidate(); // Worker alone clears crypto caches.
}
