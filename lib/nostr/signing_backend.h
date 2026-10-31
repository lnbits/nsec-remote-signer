#pragma once
#include <Arduino.h>
namespace nostr { namespace signing {
// Owned by the crypto task. Context contains blinding state, never a private key.
bool sign(const String& privateKey, const uint8_t digest[32], uint8_t signature[64]);
bool verify(const uint8_t publicKey[32], const uint8_t digest[32], const uint8_t signature[64]);
}}
