#pragma once
#include <Nostr.h>
#include <mbedtls/base64.h>
#include <mbedtls/cipher.h>
#include <mbedtls/platform_util.h>

// v2's Nip04::decrypt takes a complete signed kind-4 event. NIP-46 supplies
// only a peer and ciphertext. Use this adapter only for verified legacy
// envelopes and authorized nip04_decrypt requests, never on NIP-44 failure.
namespace SignerProtocol {
inline bool decryptLegacy(const Nostr::Key& key, const char* peer, const char* payload,
                          Nostr::Text& result) {
    result.reset();
    const char* sep = strstr(payload, "?iv=");
    if (!sep || sep == payload || sep - payload > 87384 || (sep - payload) % 4 ||
        strlen(sep + 4) != 24) return false;
    uint8_t iv[16], secret[32];
    size_t ivSize = 0, size = 0, written = 0;
    Nostr::Text cipher, plain;
    if (mbedtls_base64_decode(iv, sizeof iv, &ivSize,
            reinterpret_cast<const uint8_t*>(sep + 4), 24) || ivSize != sizeof iv ||
        !cipher.resize((sep - payload) / 4 * 3) ||
        mbedtls_base64_decode(reinterpret_cast<uint8_t*>(cipher.data()), cipher.size(), &size,
            reinterpret_cast<const uint8_t*>(payload), sep - payload) ||
        !size || size > 65536 || size % 16 || !plain.resize(size + 16) ||
        !key.sharedSecret(peer, secret)) return false;

    mbedtls_cipher_context_t ctx;
    mbedtls_cipher_init(&ctx);
    bool ok = !mbedtls_cipher_setup(&ctx, mbedtls_cipher_info_from_type(MBEDTLS_CIPHER_AES_256_CBC)) &&
              !mbedtls_cipher_setkey(&ctx, secret, 256, MBEDTLS_DECRYPT) &&
              !mbedtls_cipher_set_padding_mode(&ctx, MBEDTLS_PADDING_PKCS7) &&
              !mbedtls_cipher_crypt(&ctx, iv, sizeof iv,
                  reinterpret_cast<const uint8_t*>(cipher.data()), size,
                  reinterpret_cast<uint8_t*>(plain.data()), &written);
    mbedtls_cipher_free(&ctx);
    mbedtls_platform_zeroize(secret, sizeof secret);
    if (!ok || memchr(plain.data(), 0, written) || !result.resize(written)) return false;
    memcpy(result.data(), plain.data(), written);
    return true; // A valid empty plaintext is distinct from decryption failure.
}
}
