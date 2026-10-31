#pragma once
#include <Arduino.h>
namespace nostr {
// Strict NIP-01 hash and BIP-340 verification, recipient and freshness checked.
bool authenticateRequest(const String& event, const String& recipient, uint32_t now, String& peer, String& content, String& id);
}
