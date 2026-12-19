#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <memory>
#include "relay_state.h"

namespace CryptoWorker {
enum class Operation { DecryptRequest, Sign, Nip04Encrypt, Nip04Decrypt, Nip44Encrypt, Nip44Decrypt, Reply, ErrorReply };
struct Keys {
    Nostr::Key device, user;
    uint32_t identity = 0;
};
struct Job {
    Operation operation = Operation::DecryptRequest;
    uint32_t generation = 0, identity = 0, permission = 0;
    String peer, requestId, data, target;
    DynamicJsonDocument event{0};
    uint16_t kind = 0;
    Relay::Completion completion = Relay::Completion::Response;
    Nostr::Text output;
    bool legacy = false, success = false, rejected = false;
};
bool init();
void setKeys(std::unique_ptr<Keys> keys);
bool submit(Job* job); // Takes ownership on success only; one outstanding job total.
Job* take(); // Caller owns completed result.
void invalidate(); // Worker alone clears crypto caches.
}
