#include "signing_backend.h"
#include "crypto_cache.h"
#include <secp256k1.h>
#include <secp256k1_extrakeys.h>
#include <secp256k1_schnorrsig.h>
#include <esp_system.h>
namespace nostr { namespace signing {
static secp256k1_context* context() {
    static secp256k1_context* ctx = nullptr;
    if (!ctx) {
        ctx = secp256k1_context_create(SECP256K1_CONTEXT_NONE);
        uint8_t seed[32]; esp_fill_random(seed, sizeof(seed));
        if (ctx && !secp256k1_context_randomize(ctx, seed)) {
            secp256k1_context_destroy(ctx); ctx = nullptr;
        }
        crypto::wipe(seed, sizeof(seed));
    }
    return ctx;
}
bool sign(const String& hex, const uint8_t digest[32], uint8_t signature[64]) {
    if (hex.length()!=64) return false;
    uint8_t key[32]={}, aux[32];
    for (size_t i=0;i<64;++i) {
        char c=hex[i]; int n=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;
        if(n<0) { crypto::wipe(key,sizeof(key)); return false; }
        key[i/2] |= n << (i%2?0:4);
    }
    secp256k1_keypair pair;
    auto* ctx=context();
    esp_fill_random(aux,sizeof(aux));
    bool ok=ctx && secp256k1_keypair_create(ctx,&pair,key) && secp256k1_schnorrsig_sign32(ctx,signature,digest,&pair,aux);
    crypto::wipe(key,sizeof(key)); crypto::wipe(aux,sizeof(aux)); crypto::wipe(&pair,sizeof(pair));
    return ok;
}
bool verify(const uint8_t pub[32],const uint8_t digest[32],const uint8_t signature[64]) {
    secp256k1_xonly_pubkey key;
    return secp256k1_xonly_pubkey_parse(secp256k1_context_static,&key,pub) &&
        secp256k1_schnorrsig_verify(secp256k1_context_static,signature,digest,32,&key);
}
}}
