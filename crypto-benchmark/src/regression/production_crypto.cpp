#include <Arduino.h>
#include "../../legacy/nostr/crypto_cache.h"
uint32_t regressionClock = 0;
#define millis() regressionClock
#include "../../legacy/nostr/crypto_cache.cpp"
#undef millis
unsigned regressionSecretCount() {
    unsigned count = 0;
    for (auto& e : nostr::crypto::secrets) if (e.valid) ++count;
    return count;
}
bool regressionSecretsWiped() {
    for (auto& e : nostr::crypto::secrets) {
        for (auto b : e.secret) if (b) return false;
        for (auto b : e.conversation) if (b) return false;
        for (auto b : e.identity) if (b) return false;
        if (e.valid) return false;
    }
    for (auto& e : nostr::crypto::keys) if (e.key) return false;
    return true;
}
