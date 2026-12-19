#include <Arduino.h>
#include <Bitcoin.h>
#include <Hash.h>
#include <ArduinoJson.h>
#include <aes.h>
#include <mbedtls/aes.h>
#include <esp_timer.h>
#include <esp_arduino_version.h>
#include <sdkconfig.h>
#include <functional>
#include <vector>
#include "nostr.h"
#include "../baseline/nostr/nip44/nip44.h"
#include "../baseline/nostr/nip44/helpers.h"
#include "local_keys.h"
#define STR_IMPL(x) #x
#define STR(x) STR_IMPL(x)
#define BENCH_ARDUINO_VERSION STR(ESP_ARDUINO_VERSION_MAJOR) "." STR(ESP_ARDUINO_VERSION_MINOR) "." STR(ESP_ARDUINO_VERSION_PATCH)

extern bool benchLogOutput;
void benchTrack(bool);
void benchCleanup();
void benchResetCaches();
static PrivateKey signer, peer;
static PublicKey signerPub, peerPub;
static String peerHex, peerPrivate, sharedHex;
static uint8_t shared[32], digest[32];
static volatile uint32_t sink;
static unsigned failures = 0;
static int measuredIterations = 100;
static const uint32_t timestamp = 1700000000;

// The host verifies each signature independently after the timed interval.
// A negative result or timeout invalidates the corresponding sample.
static bool verifySignature(SchnorrSignature sig, const uint8_t* hash) {
    Serial.printf("VERIFY,%s,%s,%s\n",BENCH_PUBLIC_HEX,toHex(hash,32).c_str(),String(sig).c_str());
    Serial.flush();
    unsigned long start=millis();
    while(millis()-start<5000) {
        if(Serial.available()){char c=Serial.read();if(c=='Y')return true;if(c=='N')return false;}
        delay(1);
    }
    return false;
}

static bool verifyEvent(String wire) {
    DynamicJsonDocument doc(32768);
    if (deserializeJson(doc, wire)) return false;
    JsonObject e = doc.is<JsonArray>() ? doc[1].as<JsonObject>() : doc.as<JsonObject>();
    if (e.isNull()) return false;
    DynamicJsonDocument canonical(24576);
    JsonArray a = canonical.to<JsonArray>();
    a.add(0); a.add(e["pubkey"]); a.add(e["created_at"]); a.add(e["kind"]);
    a.add(e["tags"]); a.add(e["content"]);
    String serialized; serializeJson(a, serialized);
    uint8_t hash[32]; sha256(serialized, hash);
    if (toHex(hash,32) != e["id"].as<String>()) return false;
    SchnorrSignature sig(e["sig"].as<const char*>());
    return verifySignature(sig,hash);
}

// Same getNote wire shape and signing implementation; reuse the parsed key and
// avoid getNote's extra publicKey() call after signing. Fixtures contain plain ASCII.
static String fastNote(const String& content) {
    String canonical = "[0,\"" + String(BENCH_PUBLIC_HEX) + "\"," + String(timestamp) + ",1,[],\"" + content + "\"]";
    uint8_t hash[32]; sha256(canonical,hash);
    SchnorrSignature sig=signer.schnorr_sign(hash);
    return "{\"id\":\"" + toHex(hash,32) + "\",\"pubkey\":\"" + String(BENCH_PUBLIC_HEX) + "\",\"created_at\":" + String(timestamp) + ",\"kind\":1,\"tags\":[],\"content\":\"" + content + "\",\"sig\":\"" + String(sig) + "\"}";
}
static String fastResponse(const String& response) {
    String cipher=encryptMessageNip44(response,sharedHex);
    String canonical=nostr::getSerialisedEncryptedDmArray(BENCH_PUBLIC_HEX,peerHex.c_str(),24133,timestamp,cipher);
    uint8_t hash[32]; sha256(canonical,hash);
    String id=toHex(hash,32), sig=String(signer.schnorr_sign(hash));
    return nostr::getSerialisedEncryptedDmObject(BENCH_PUBLIC_HEX,peerHex.c_str(),24133,id,timestamp,cipher,sig);
}

// First call is cold at the application cache boundary, not a CPU/cache flush.
// Validation runs after every operation, including warmups and the first call.
static void measure(const char* name,size_t bytes,const std::function<void()>& prepare,
                    const std::function<void()>& op,const std::function<bool()>& valid) {
    benchResetCaches();
    Serial.printf("CASE,%s,%u\n",name,(unsigned)bytes); Serial.flush();
    for(int i=-6;i<measuredIterations;++i) {
        prepare(); Serial.flush();
        uint32_t before=ESP.getFreeHeap();
        int64_t t=esp_timer_get_time(); op(); uint64_t elapsed=esp_timer_get_time()-t;
        uint32_t after=ESP.getFreeHeap();
        bool ok=valid(); benchCleanup();
        if(!ok) ++failures;
        // -6 = first call; -5..-1 = warmups; 0..99 = measured samples.
        Serial.printf("SAMPLE,%s,%u,%d,%llu,%u,%u,%d\n",name,(unsigned)bytes,i,elapsed,before,after,ok);
        delay(1);
    }
}
static void aesSoftware(uint8_t* out,size_t n,const uint8_t* key,const uint8_t* iv,bool decrypt) {
    AES_ctx ctx; AES_init_ctx_iv(&ctx,key,iv);
    if(decrypt) AES_CBC_decrypt_buffer(&ctx,out,n); else AES_CBC_encrypt_buffer(&ctx,out,n);
}
static int aesHardware(uint8_t* out,size_t n,const uint8_t* key,const uint8_t* iv,bool decrypt) {
    mbedtls_aes_context ctx; mbedtls_aes_init(&ctx);
    uint8_t ivCopy[16]; memcpy(ivCopy,iv,16);
    int rc=decrypt ? mbedtls_aes_setkey_dec(&ctx,key,256) : mbedtls_aes_setkey_enc(&ctx,key,256);
    if(!rc) rc=mbedtls_aes_crypt_cbc(&ctx,decrypt?MBEDTLS_AES_DECRYPT:MBEDTLS_AES_ENCRYPT,n,ivCopy,out,out);
    mbedtls_aes_free(&ctx); return rc;
}
static bool aesKnownAnswer() {
    uint8_t key[32],iv[16],plain[16],expected[16],a[16],b[16];
    fromHex("603deb1015ca71be2b73aef0857d77811f352c073b6108d72d9810a30914dff4",key,32);
    fromHex("000102030405060708090a0b0c0d0e0f",iv,16);
    fromHex("6bc1bee22e409f96e93d7e117393172a",plain,16);
    fromHex("f58c4c04d6e5f1ba779eabfb5f7bfbd6",expected,16);
    memcpy(a,plain,16);memcpy(b,plain,16);aesSoftware(a,16,key,iv,false);
    if(aesHardware(b,16,key,iv,false)||memcmp(a,expected,16)||memcmp(a,b,16))return false;
    aesSoftware(a,16,key,iv,true);
    return !aesHardware(b,16,key,iv,true)&&!memcmp(a,plain,16)&&!memcmp(b,plain,16);
}
static void runSuite() {
    failures=0;
    Serial.printf("META,cpu_mhz,%u\nMETA,arduino,%s\nMETA,idf,%s\nMETA,heap,%u\nMETA,psram,%u\nMETA,firmware_bytes,%u\n",ESP.getCpuFreqMHz(),BENCH_ARDUINO_VERSION,ESP.getSdkVersion(),ESP.getFreeHeap(),ESP.getPsramSize(),ESP.getSketchSize());
#ifdef CONFIG_MBEDTLS_HARDWARE_AES
    Serial.println("META,mbedtls_hardware_aes,1");
#else
    Serial.println("META,mbedtls_hardware_aes,0");
#endif
    uint8_t key[32],other[32]={0};other[31]=2;
    fromHex(BENCH_PRIVATE_HEX,key,32);signer=PrivateKey(key); peer=PrivateKey(other);
    signerPub=signer.publicKey(); peerPub=peer.publicKey();
    uint8_t x[32];signerPub.x(x,32);
    if(toHex(x,32)!=BENCH_PUBLIC_HEX || !aesKnownAnswer()) {Serial.println("FATAL,fixture_or_aes");return;}
    peerPub.x(x,32);peerHex=toHex(x,32);peerPrivate=toHex(other,32);
    // Parse x-only peers using the even-Y representation used by the baseline.
    peerPub=PublicKey(("02"+peerHex).c_str());
    signer.ecdh(peerPub,shared,false); sharedHex=toHex(shared,32);
    if(generateSharedSecret(BENCH_PRIVATE_HEX,peerHex)!=sharedHex || generateSharedSecret(peerPrivate,BENCH_PUBLIC_HEX)!=sharedHex) {Serial.println("FATAL,ecdh_mismatch");return;}
    sha256(String("crypto benchmark digest"),digest);
    nostr::initMemorySpace(32768,32768);benchTrack(true);
    auto noop=[](){};
    PublicKey parsed;
    measure("public_key_getter",0,noop,[&](){parsed=signer.publicKey();},[&](){parsed.x(x,32);return toHex(x,32)==BENCH_PUBLIC_HEX;});
    measure("public_key_derive",0,noop,[&](){PrivateKey fresh(key);parsed=fresh.publicKey();},[&](){parsed.x(x,32);return toHex(x,32)==BENCH_PUBLIC_HEX;});
    String reconstructed;
    measure("public_reconstruct_gmp",0,noop,[&](){reconstructed=reconstructPublicKey(peerHex);},[&](){uint8_t raw[64];fromHex(reconstructed,raw,64);PublicKey p(raw,true);return p.toString()==peerPub.toString();});
    measure("public_parse_compressed",0,noop,[&](){parsed=PublicKey(("02"+peerHex).c_str());},[&](){return parsed.toString()==peerPub.toString();});
    uint8_t result[32];
    measure("ecdh_parsed",0,noop,[&](){signer.ecdh(peerPub,result,false);},[&](){return !memcmp(result,shared,32);});
    String secretResult;
    measure("shared_secret_baseline",0,noop,[&](){secretResult=generateSharedSecret(BENCH_PRIVATE_HEX,peerHex);},[&](){return secretResult==sharedHex;});
    measure("shared_secret_compressed",0,noop,[&](){uint8_t k[32];fromHex(BENCH_PRIVATE_HEX,k,32);PrivateKey p(k);PublicKey q(("02"+peerHex).c_str());p.ecdh(q,result,false);secretResult=toHex(result,32);},[&](){return secretResult==sharedHex;});
    SchnorrSignature signature;
    measure("schnorr_fresh_key",32,noop,[&](){uint8_t k[32];fromHex(BENCH_PRIVATE_HEX,k,32);PrivateKey p(k);signature=p.schnorr_sign(digest);},[&](){return verifySignature(signature,digest);});
    measure("schnorr_reused_key",32,noop,[&](){signature=signer.schnorr_sign(digest);},[&](){return verifySignature(signature,digest);});
    bool verified=false;
    measure("schnorr_verify",32,noop,[&](){verified=signerPub.schnorr_verify(signature,digest);},[&](){return verified;});
    for(size_t n : {32,256,1024,4096}) {
        String payload;payload.reserve(n);for(size_t j=0;j<n;++j)payload+=static_cast<char>('a'+(j%26));
        if(payload.length()!=n){Serial.println("FATAL,payload_size");return;}
        std::vector<uint8_t> plain(n),cipher(n),buffer(n); uint8_t iv[16]={0};
        memcpy(plain.data(),payload.c_str(),n);cipher=plain;aesSoftware(cipher.data(),n,key,iv,false);
        for(bool decrypt : {false,true}) for(bool hw : {false,true}) {
            int rc=0;
            const char* name=hw?(decrypt?"aes_mbedtls_decrypt":"aes_mbedtls_encrypt"):(decrypt?"aes_baseline_decrypt":"aes_baseline_encrypt");
            measure(name,n,[&](){buffer=decrypt?cipher:plain;},[&](){if(hw)rc=aesHardware(buffer.data(),n,key,iv,decrypt);else aesSoftware(buffer.data(),n,key,iv,decrypt);},[&](){return !rc&&buffer==(decrypt?plain:cipher);});
        }
        String output, input44=encryptMessageNip44(payload,sharedHex);
        measure("nip44_encrypt_baseline",n,noop,[&](){output=executeEncryptMessageNip44(payload,BENCH_PRIVATE_HEX,peerHex);},[&](){return decryptMessageNip44(output,sharedHex)==payload;});
        measure("nip44_encrypt_cached_secret",n,noop,[&](){output=encryptMessageNip44(payload,sharedHex);},[&](){return decryptMessageNip44(output,sharedHex)==payload;});
        measure("nip44_decrypt_baseline",n,noop,[&](){output=executeDecryptMessageNip44(input44,BENCH_PRIVATE_HEX,peerHex);},[&](){return output==payload;});
        measure("nip44_decrypt_cached_secret",n,noop,[&](){output=decryptMessageNip44(input44,sharedHex);},[&](){return output==payload;});
        // Strict application roundtrip validation exposes existing padding defects.
        measure("nip04_encrypt_baseline",n,noop,[&](){output=nostr::getCipherText(BENCH_PRIVATE_HEX,peerHex.c_str(),payload);},[&](){return nostr::decryptNip04Ciphertext(output,peerPrivate,BENCH_PUBLIC_HEX)==payload;});
        String input04=nostr::getCipherText(peerPrivate.c_str(),BENCH_PUBLIC_HEX,payload);benchCleanup();
        measure("nip04_decrypt_baseline",n,noop,[&](){output=nostr::decryptNip04Ciphertext(input04,BENCH_PRIVATE_HEX,peerHex);},[&](){return output==payload;});
        Serial.printf("DIAG,nip04,%u,decoded_bytes,%u,prefix_matches,%d\n",(unsigned)n,output.length(),output.startsWith(payload));
        String content;
        measure("event_baseline",n,[&](){content=payload;},[&](){output=nostr::getNote(BENCH_PRIVATE_HEX,BENCH_PUBLIC_HEX,timestamp,content,1);},[&](){return verifyEvent(output);});
        measure("event_reused_key_no_extra_pub",n,noop,[&](){output=fastNote(payload);},[&](){return verifyEvent(output);});
        if(n==256) {
            measure("event_logging_redacted",n,[&](){content=payload;benchLogOutput=true;},[&](){output=nostr::getNote(BENCH_PRIVATE_HEX,BENCH_PUBLIC_HEX,timestamp,content,1);Serial.flush();},[&](){benchLogOutput=false;return verifyEvent(output);});
        }
        DynamicJsonDocument req(16384),ev(8192);ev["kind"]=1;ev["created_at"]=timestamp;ev.createNestedArray("tags");ev["content"]=payload;
        String evString;serializeJson(ev,evString);req["id"]="benchmark";req["method"]="sign_event";req.createNestedArray("params").add(evString);
        String reqString;serializeJson(req,reqString);String encryptedRequest=encryptMessageNip44(reqString,sharedHex);
        String signedNote;
        for(bool fast : {false,true}) {
            bool parsedOK=false;
            measure(fast?"request_cached_secret_fast_event":"request_baseline",n,noop,[&](){
                String decrypted=fast?decryptMessageNip44(encryptedRequest,sharedHex):executeDecryptMessageNip44(encryptedRequest,BENCH_PRIVATE_HEX,peerHex);
                DynamicJsonDocument r(16384),e(8192);parsedOK=!deserializeJson(r,decrypted);String eventJson=r["params"][0].as<String>();parsedOK=parsedOK&&!deserializeJson(e,eventJson);
                String c=e["content"].as<String>();signedNote=fast?fastNote(c):nostr::getNote(BENCH_PRIVATE_HEX,BENCH_PUBLIC_HEX,timestamp,c,1);
                DynamicJsonDocument response(16384);response["id"]="benchmark";response["result"]=signedNote;String responseString;serializeJson(response,responseString);
                output=fast?fastResponse(responseString):nostr::getEncryptedDm(BENCH_PRIVATE_HEX,BENCH_PUBLIC_HEX,peerHex.c_str(),24133,timestamp,responseString,"nip44");
            },[&](){
                if(!parsedOK||!verifyEvent(signedNote)||!verifyEvent(output))return false;
                DynamicJsonDocument outer(32768),response(16384);if(deserializeJson(outer,output))return false;
                String c=outer[1]["content"].as<String>();String decrypted=decryptMessageNip44(c,sharedHex);
                if(deserializeJson(response,decrypted))return false;
                return response["result"].as<String>()==signedNote;
            });
        }
    }
    benchTrack(false);benchResetCaches();
    Serial.printf("DONE,%u\n",failures);Serial.flush();
}
void setup(){Serial.begin(115200);delay(1000);Serial.println("READY,send_G_to_run_R_to_reboot");}
void loop(){if(Serial.available()){char c=Serial.read();if(c=='G'){measuredIterations=100;runSuite();}if(c=='T'){measuredIterations=1;runSuite();}if(c=='R'){Serial.flush();delay(100);ESP.restart();}}delay(10);}
