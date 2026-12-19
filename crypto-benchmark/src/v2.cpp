// Offline NIP-46 regression using disposable identities. Run scripts/regression.py.
#include <Arduino.h>
#include <esp_timer.h>
#include <bootloader_random.h>
#include "signer_protocol.h"
#include "nip04_payload.h"

SET_LOOP_TASK_STACK_SIZE(16384);

static unsigned checks, failures;
static void check(bool ok, const char* name) {
    ++checks;
    if (!ok) ++failures;
    Serial.printf("CHECK,%s,%s\n", name, ok ? "PASS" : "FAIL");
}

static bool verify(const Nostr::Text& json, JsonDocument& doc) {
    if (!Nostr::verifyEvent(json.c_str(), json.size()) || deserializeJson(doc, json.c_str())) return false;
    Serial.printf("VERIFY,%s,%s,%s\n", doc["pubkey"].as<const char*>(),
                  doc["id"].as<const char*>(), doc["sig"].as<const char*>());
    const uint32_t start = millis();
    while (!Serial.available() && millis() - start < 5000) delay(1);
    return Serial.read() == 'Y';
}

static void run() {
    checks = failures = 0;
    Nostr::Key user, device, client;
    check(user.load("0000000000000000000000000000000000000000000000000000000000000001") &&
          device.load("0000000000000000000000000000000000000000000000000000000000000002") &&
          client.load("0000000000000000000000000000000000000000000000000000000000000003"), "load_keys");
    DynamicJsonDocument decoded(32768);
    for (size_t n : {32, 256, 1024, 4096, 12000}) {
        String content = "quote\" slash\\ newline\n";
        content.reserve(n);
        while (content.length() < n) content += 'x';
        StaticJsonDocument<512> note;
        note["kind"] = 1;
        note["created_at"] = 1700000000;
        note["content"] = content.c_str();
        auto tag = note.createNestedArray("tags").createNestedArray();
        tag.add("p");
        tag.add(client.publicKey());
        Nostr::Text signedNote, response;
        const int64_t start = esp_timer_get_time();
        const bool signedOk = SignerProtocol::sign(user, note.as<JsonObjectConst>(), signedNote);
        Serial.printf("TIMING,sign_%u,%lld\n", unsigned(n), esp_timer_get_time() - start);
        check(signedOk && verify(signedNote, decoded) && decoded["pubkey"] == user.publicKey() &&
              decoded["content"] == content && decoded["tags"][0][1] == client.publicKey(), "sign_event");
        check(SignerProtocol::response("test", signedNote.c_str(), false, response), "encode_result");
        for (bool legacy : {false, true}) {
            Nostr::Text event, plain;
            check(SignerProtocol::wrap(device, client.publicKey(), 1700000000, response.c_str(), legacy, event) &&
                  verify(event, decoded) && decoded["kind"] == Relay::SIGNER_KIND &&
                  decoded["pubkey"] == device.publicKey() && decoded["tags"][0][1] == client.publicKey(),
                  "response_signature");
            const char* cipher = decoded["content"];
            bool opened = cipher && (legacy
                ? SignerProtocol::decryptLegacy(client, device.publicKey(), cipher, plain)
                : Nostr::Nip44::decrypt(client, device.publicKey(), cipher, plain));
            check(opened && !strcmp(plain.c_str(), response.c_str()), legacy ? "nip04" : "nip44");
        }
    }
    Nostr::Text cipher, plain;
    check(Nostr::Nip04::encrypt(user, client.publicKey(), "", cipher) &&
          SignerProtocol::decryptLegacy(client, user.publicKey(), cipher.c_str(), plain) &&
          plain.size() == 0, "empty_legacy_payload");
    check(!SignerProtocol::decryptLegacy(client, user.publicKey(), "bad?iv=bad", plain),
          "invalid_legacy_payload");
    Serial.printf("DONE,%u,%u\n", checks, failures);
}

void setup() {
    Serial.begin(115200);
    // The offline benchmark runs without the WiFi radio.
    bootloader_random_enable();
    Serial.println("READY,regression_send_G");
}
void loop() {
    if (Serial.available()) {
        char command = Serial.read();
        if (command == 'G') run();
        if (command == 'R') ESP.restart();
    }
    delay(10);
}
