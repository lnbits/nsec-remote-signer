#include <Arduino.h>
#include <Bitcoin.h>
#include <Hash.h>
#include "signing_backend.h"
#include "event_auth.h"
#include <secp256k1.h>
#include <secp256k1_extrakeys.h>
#include <secp256k1_schnorrsig.h>
#include <ArduinoJson.h>
#include <aes.h>
#include <esp_timer.h>
#include "nostr.h"
#include "crypto_cache.h"
#include "nip44/nip44.h"
#include "nip44/helpers.h"

extern uint32_t regressionClock;
unsigned regressionSecretCount();
bool regressionSecretsWiped();
static unsigned checks = 0, failures = 0;
static String privA, privB, pubA, pubB;
static PrivateKey keyA, keyB;
static void check(bool ok, const char* name) {
    ++checks;
    if (!ok) ++failures;
    Serial.printf("CHECK,%s,%s\n", name, ok ? "PASS" : "FAIL");
    Serial.flush();
}
static bool equalBytes(const String& a, const String& b) {
    return a.length() == b.length() && memcmp(a.c_str(), b.c_str(), a.length()) == 0;
}
static String scalar(uint8_t n) { uint8_t raw[32] = {}; raw[31] = n; return toHex(raw,32); }
static bool verifyEvent(const String& wire) {
    DynamicJsonDocument doc(32768), canonical(32768);
    if (deserializeJson(doc,wire)) return false;
    JsonObject e = doc.is<JsonArray>() ? doc[1].as<JsonObject>() : doc.as<JsonObject>();
    JsonArray a = canonical.to<JsonArray>();
    a.add(0);a.add(e["pubkey"]);a.add(e["created_at"]);a.add(e["kind"]);a.add(e["tags"]);a.add(e["content"]);
    String raw;serializeJson(a,raw);
    byte hash[32];sha256(raw,hash);
    if (toHex(hash,32) != e["id"].as<String>()) return false;
    // Independently verified on the host; no private keys or shared secrets sent.
    Serial.printf("VERIFY,%s,%s,%s\n",e["pubkey"].as<const char*>(),toHex(hash,32).c_str(),e["sig"].as<const char*>());
    Serial.flush();
    auto start=millis();
    while (millis()-start < 5000) {
        if (Serial.available()) {char c=Serial.read(); if(c=='Y')return true;if(c=='N')return false;}
        delay(1);
    }
    return false;
}
static void cacheTests() {
    using namespace nostr::crypto;
    clearCaches();
    uint8_t expected[32], actual[32], reversed[32];
    keyA.ecdh(keyB.publicKey(),expected,false);
    check(sharedSecret(privA,pubB,actual) && memcmp(actual,expected,32)==0,"ecdh_reference");
    check(sharedSecret(privB,pubA,reversed) && memcmp(actual,reversed,32)==0,"ecdh_symmetric");
    check(regressionSecretCount()==2,"cache_identity_separation");
    check(sharedSecret(privA,pubB,actual) && regressionSecretCount()==2,"cache_reuse");
    String uppercase=privA;uppercase.toUpperCase();String peer=pubB;peer.toUpperCase();
    check(sharedSecret(uppercase,peer,actual) && regressionSecretCount()==2,"cache_hex_case_normalization");
    for (uint8_t i=3;i<15;++i) {
        uint8_t raw[32]={};raw[31]=i;PrivateKey key(raw);
        keyA.ecdh(key.publicKey(),expected,false);
        check(sharedSecret(privA,key.publicKey().x(),actual) && memcmp(actual,expected,32)==0,"cache_eviction_peer");
    }
    check(regressionSecretCount()==8,"cache_bounded");
    keyA.ecdh(keyB.publicKey(),expected,false);
    check(sharedSecret(privA,pubB,actual) && memcmp(actual,expected,32)==0,"evicted_peer_recomputed");
    for (uint8_t i=3;i<9;++i) {
        uint8_t raw[32]={};raw[31]=i;PrivateKey key(raw);
        key.ecdh(keyB.publicKey(),expected,false);
        check(sharedSecret(scalar(i),pubB,actual) && memcmp(actual,expected,32)==0,"key_cache_eviction");
    }
    check(!sharedSecret(scalar(0),pubB,actual),"reject_zero_scalar");
    check(!sharedSecret("fffffffffffffffffffffffffffffffebaaedce6af48a03bbfd25e8cd0364141",pubB,actual),"reject_order_scalar");
    check(!sharedSecret(privA,"fffffffffffffffffffffffffffffffffffffffffffffffffffffffefffffc2f",actual),"reject_out_of_field_peer");
    check(!sharedSecret(privA,scalar(0),actual),"reject_off_curve_peer");
    check(!sharedSecret("bad",pubB,actual),"reject_invalid_hex");
    uint8_t zero[32]={};check(memcmp(actual,zero,32)==0,"failure_clears_output");
    regressionClock += 300000;
    expireCaches();check(regressionSecretsWiped(),"expired_entries_wiped");
    regressionClock = 0xfffffff0;
    check(sharedSecret(privA,pubB,actual),"cache_before_clock_wrap");
    regressionClock += 300000;
    expireCaches();check(regressionSecretsWiped(),"expiry_across_clock_wrap");
    check(sharedSecret(privA,pubB,actual),"cache_after_expiry");
    clearCaches();check(regressionSecretsWiped(),"explicit_invalidation_wipes");
}
static void aesTests() {
    byte key[32],iv[16],plain[16];
    fromHex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4",key,32);
    fromHex("000102030405060708090a0b0c0d0e0f",iv,16);
    fromHex("6bc1bee22e409f96e93d7e117393172a",plain,16);
    String msg(reinterpret_cast<char*>(plain),16);
    String cipher=nostr::encryptData(key,iv,msg);
    check(cipher.substring(0,32)=="f58c4c04d6e5f1ba779eabfb5f7bfbd6","aes_nist_encrypt");
    byte encrypted[32];fromHex(cipher,encrypted,32);
    check(equalBytes(nostr::decryptData(key,iv,encrypted,32),msg),"aes_nist_decrypt_padded");
    const size_t sizes[]={0,1,15,16,17,31,32,256,1024,4096};
    for (size_t n:sizes) {
        String content;content.reserve(n);
        for(size_t i=0;i<n;++i) content+=char('A'+i%26);
        if(n>3){content.setCharAt(0,' ');content.setCharAt(n-1,'\n');content.setCharAt(n-2,'\t');}
        String hex=nostr::encryptData(key,iv,content);
        const size_t total=n+16-n%16;
        std::vector<byte> ref(total,16-n%16);memcpy(ref.data(),content.c_str(),n);
        AES_ctx ctx;AES_init_ctx_iv(&ctx,key,iv);AES_CBC_encrypt_buffer(&ctx,ref.data(),total);
        check(hex==toHex(ref.data(),total),"aes_software_equivalence");
        check(equalBytes(nostr::decryptData(key,iv,ref.data(),ref.size()),content),"aes_exact_unpadding");
        String wire=nostr::getCipherText(privA.c_str(),pubB.c_str(),content);
        check(!wire.isEmpty() && equalBytes(nostr::decryptNip04Ciphertext(wire,privB,pubA),content),"nip04_roundtrip");
        if(n) {
            String cipher44=executeEncryptMessageNip44(content,privA,pubB);
            check(!cipher44.isEmpty() && equalBytes(executeDecryptMessageNip44(cipher44,privB,pubA),content),"nip44_roundtrip");
        }
    }
    String binary("a\0b\t ",5);
    String binaryWire=nostr::getCipherText(privA.c_str(),pubB.c_str(),binary);
    check(equalBytes(nostr::decryptNip04Ciphertext(binaryWire,privB,pubA),binary),"nip04_embedded_nul");
    String repeated;for(int i=0;i<256;++i)repeated+='z';
    // Warm both identities before measuring retained heap across repeated calls.
    { String wire=nostr::getCipherText(privA.c_str(),pubB.c_str(),repeated);
      nostr::decryptNip04Ciphertext(wire,privB,pubA); }
    uint32_t before=ESP.getFreeHeap();bool repeatedOk=true;
    for(int i=0;i<128;++i) {
        String wire=nostr::getCipherText(privA.c_str(),pubB.c_str(),repeated);
        repeatedOk &= equalBytes(nostr::decryptNip04Ciphertext(wire,privB,pubA),repeated);
    }
    check(repeatedOk,"nip04_repeated_roundtrips");
    uint32_t after=ESP.getFreeHeap();
    check(after+512>=before,"nip04_no_retained_buffer_leak");
    Serial.printf("HEAP,nip04_128_roundtrips,%u,%u\n",before,after);
    // Invalid PKCS#7 blocks encrypted with the independent software AES.
    for (byte pad: {byte(0),byte(17),byte(2)}) {
        byte invalid[16]={};invalid[15]=pad;
        AES_ctx ctx;AES_init_ctx_iv(&ctx,key,iv);AES_CBC_encrypt_buffer(&ctx,invalid,16);
        check(nostr::decryptData(key,iv,invalid,16).isEmpty(),"reject_invalid_pkcs7");
    }
    for (const char* input: {"missing", "!!!!?iv=AAAA", "AAAA?iv=AAAA", "AAAA?iv=AAAAAAAAAAAAAAAAAAAAAA==", "AAAAAAAAAAAAAAAAAAAAAA==?iv=AAAA"}) {
        String wire(input);check(nostr::decryptNip04Ciphertext(wire,privB,pubA).isEmpty(),"reject_malformed_nip04");
    }
    String sample="authenticated";
    String cipher44=executeEncryptMessageNip44(sample,privA,pubB);
    cipher44.setCharAt(50,cipher44[50]=='A'?'B':'A');
    check(executeDecryptMessageNip44(cipher44,privB,pubA).isEmpty(),"reject_tampered_nip44");
}
static void eventTests() {
    String escaped = "quotes \" slash \\ tab\t line\n return\r";
    String original = escaped;
    String signedEscaped = nostr::getNote(privA.c_str(), pubA.c_str(), 1700000000, escaped, 1, "[]");
    check(verifyEvent(signedEscaped), "escaped_event_signature");
    check(equalBytes(escaped, original), "signing_does_not_modify_content");
    DynamicJsonDocument escapedDoc(2048);
    check(!deserializeJson(escapedDoc, signedEscaped) && equalBytes(escapedDoc["content"].as<String>(), original), "escaped_content_roundtrip");

    for (size_t n: {32,256,1024,4096}) {
        String content;content.reserve(n);for(size_t i=0;i<n;++i)content+='x';
        check(verifyEvent(nostr::getNote(privA.c_str(),pubA.c_str(),1700000000,content,1,"[]")),"signed_event");
        for(const char* protocol:{"nip44","nip04"}) {
            String response=nostr::getEncryptedDm(privA.c_str(),pubA.c_str(),pubB.c_str(),24133,1700000000,content,protocol);
            check(verifyEvent(response),"signed_response");
            DynamicJsonDocument doc(32768);deserializeJson(doc,response);
            String encrypted=doc[1]["content"].as<String>();
            String plain=String(protocol)=="nip44" ? executeDecryptMessageNip44(encrypted,privB,pubA) : nostr::decryptNip04Ciphertext(encrypted,privB,pubA);
            check(equalBytes(plain,content),"response_exact_roundtrip");
        }
    }
    // Record actual production cold/hot timings; setup and checks stay outside.
    String content;for(int i=0;i<256;++i)content+='x';
    nostr::crypto::clearCaches();
    for(int i=0;i<6;++i) {
        int64_t start=esp_timer_get_time();String cipher=executeEncryptMessageNip44(content,privA,pubB);int64_t elapsed=esp_timer_get_time()-start;
        check(equalBytes(executeDecryptMessageNip44(cipher,privB,pubA),content),"timed_nip44_roundtrip");
        Serial.printf("TIMING,nip44_encrypt_256,%d,%lld\n",i,elapsed);
    }
}
static void requestTimings() {
    String content; for (int i=0;i<256;++i) content+='x';
    String request=executeEncryptMessageNip44(content,privB,pubA);
    nostr::crypto::clearCaches();
    for (int i=0;i<21;++i) {
        unsigned before=ESP.getFreeHeap();
        int64_t start=esp_timer_get_time();
        String plain=executeDecryptMessageNip44(request,privA,pubB);
        String note=nostr::getNote(privA.c_str(),pubA.c_str(),1700000000,plain,1,"[]");
        String response=nostr::getEncryptedDm(privA.c_str(),pubA.c_str(),pubB.c_str(),24133,1700000000,note,"nip44");
        int64_t elapsed=esp_timer_get_time()-start;
        check(!response.isEmpty(),"request_timing_output");
        Serial.printf("TIMING,request_256,%d,%lld,%u,%u\n",i,elapsed,before,ESP.getFreeHeap());
    }
}
#include "../../vectors/generated.h"
static void backendTimings() {
    uint8_t digest[32],sig[64];
    for(int backend=0;backend<2;++backend) {
        nostr::crypto::clearCaches();
        for(int i=0;i<21;++i) {
            String message="backend-fixture-"+String(i);sha256(message,digest);
            unsigned before=ESP.getFreeHeap();int64_t start=esp_timer_get_time();
            bool ok=true;String hex;
            if(backend==0) {
                auto* key=nostr::crypto::signingKey(privA);
                if(key) {SchnorrSignature signature=key->schnorr_sign(digest);hex=String(signature);}
                else ok=false;
            } else {ok=nostr::signing::sign(privA,digest,sig);}
            int64_t elapsed=esp_timer_get_time()-start;
            if(backend==0)fromHex(hex,sig,64);else hex=toHex(sig,64);
            check(ok && nostr::signing::verify((const uint8_t*)keyA.publicKey().x().c_str(),digest,sig)==false,"backend_invalid_ascii_key");
            uint8_t publicBytes[32];fromHex(pubA,publicBytes,32);
            check(ok && nostr::signing::verify(publicBytes,digest,sig),"backend_signature");
            Serial.printf("BACKEND,%s,%d,%lld,%u,%u\n",backend?"libsecp256k1":"uBitcoin",i,elapsed,before,ESP.getFreeHeap());
            Serial.printf("VERIFY,%s,%s,%s\n",pubA.c_str(),toHex(digest,32).c_str(),hex.c_str());Serial.flush();
            unsigned wait=millis();while(!Serial.available() && millis()-wait<5000)delay(1);
            check(Serial.available() && Serial.read()=='Y',"backend_independent_signature");
        }
    }
}
static void authenticationTests() {
    String content;for(unsigned i=0;i<1024;++i)content+='x';
    String wire=nostr::getEncryptedDm(privA.c_str(),pubA.c_str(),pubB.c_str(),24133,1700000000,content,"nip44");
    DynamicJsonDocument doc(4096);deserializeJson(doc,wire);String event;serializeJson(doc[1],event);
    String peer,cipher,id;
    check(nostr::authenticateRequest(event,pubB,1700000000,peer,cipher,id) && peer==pubA,"authenticated_request");
    check(!nostr::authenticateRequest(event,pubA,1700000000,peer,cipher,id),"reject_wrong_recipient");
    check(!nostr::authenticateRequest(event,pubB,1700000400,peer,cipher,id),"reject_stale_request");
    check(!nostr::authenticateRequest(event,pubB,1699999900,peer,cipher,id),"reject_future_request");
    String original=event;
    String signature=doc[1]["sig"].as<String>();signature.setCharAt(0,signature[0]=='0'?'1':'0');
    doc[1]["sig"]=signature;event="";serializeJson(doc[1],event);
    check(!nostr::authenticateRequest(event,pubB,1700000000,peer,cipher,id),"reject_invalid_signature");
    deserializeJson(doc,wire);
    doc[1]["kind"]=1;event="";serializeJson(doc[1],event);
    check(!nostr::authenticateRequest(event,pubB,1700000000,peer,cipher,id),"reject_wrong_kind");
    deserializeJson(doc,wire);
    doc[1].remove("sig");event="";serializeJson(doc[1],event);
    check(!nostr::authenticateRequest(event,pubB,1700000000,peer,cipher,id),"reject_missing_signature");
    deserializeJson(doc,wire);
    doc[1]["content"]="tampered";event="";serializeJson(doc[1],event);
    check(!nostr::authenticateRequest(event,pubB,1700000000,peer,cipher,id),"reject_tampered_event");
}
static void run() {
    checks=failures=0;
    byte a[32]={},b[32]={};a[31]=1;b[31]=2;keyA=PrivateKey(a);keyB=PrivateKey(b);
    privA=toHex(a,32);privB=toHex(b,32);pubA=keyA.publicKey().x();pubB=keyB.publicKey().x();
    nostr::initMemorySpace(32768,65536);
    cacheTests();aesTests();eventTests();requestTimings();conformanceTests();backendTimings();authenticationTests();
    nostr::crypto::clearCaches();
    check(regressionSecretsWiped(),"final_cache_clear");
    Serial.printf("DONE,%u,%u\n",checks,failures);Serial.flush();
}
void setup(){Serial.begin(115200);delay(1000);Serial.println("READY,regression_send_G");}
void loop(){if(Serial.available()){char c=Serial.read();if(c=='G')run();if(c=='R')ESP.restart();}delay(10);}
