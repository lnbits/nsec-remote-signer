#include "event_auth.h"
#include "bounded_json.h"
#include "json_writer.h"
#include "signing_backend.h"
#include <Hash.h>
namespace nostr {
static bool reject(unsigned line) {
#ifdef SIGNER_HARDWARE_TEST
    Serial.printf("TEST,auth_reject_line,%u\n",line);
#endif
    return false;
}
static bool hex(JsonVariantConst value,uint8_t* out,size_t bytes) {
    if(!value.is<const char*>() || value.as<JsonString>().size()!=bytes*2) return reject(__LINE__);
    const char* s=value.as<const char*>();
    for(size_t i=0;i<bytes*2;++i) {
        char c=s[i]; int n=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:-1;
        if(n<0) return reject(__LINE__);
        if(i%2) out[i/2]|=n; else out[i/2]=n<<4;
    }
    return true;
}
bool authenticateRequest(const String& wire,const String& recipient,uint32_t now,String& peer,String& content,String& id) {
    peer=content=id="";
    DynamicJsonDocument doc(0);
    if(json::parse(doc,wire.c_str(),wire.length(),json::MAX_ENVELOPE_BYTES,json::MAX_ENVELOPE_CAPACITY)) return reject(__LINE__);
    JsonObjectConst e=doc.as<JsonObjectConst>();
    uint8_t pub[32],digest[32],signature[64],claimed[32];
    if(!hex(e["pubkey"],pub,32)||!hex(e["id"],claimed,32)||!hex(e["sig"],signature,64)||
       !e["kind"].is<uint32_t>()||e["kind"].as<uint32_t>()!=24133||!e["created_at"].is<uint32_t>()||
       !e["tags"].is<JsonArrayConst>()||!e["content"].is<const char*>()) return reject(__LINE__);
    uint32_t timestamp=e["created_at"];
    if(!now || uint64_t(timestamp)+300<now || uint64_t(now)+60<timestamp) return reject(__LINE__);
    bool addressed=false;
    for(JsonVariantConst tag:e["tags"].as<JsonArrayConst>()) {
        if(!tag.is<JsonArrayConst>()) return reject(__LINE__);
        for(JsonVariantConst v:tag.as<JsonArrayConst>()) if(!v.is<const char*>()) return reject(__LINE__);
        if(tag.size()>=2 && tag[0].as<String>()=="p" && tag[1].as<String>()==recipient) addressed=true;
    }
    if(!addressed) return reject(__LINE__);
    StaticJsonDocument<256> canonical;
    // Link the large nested values rather than duplicate their storage.
    String tags; serializeJson(e["tags"],tags);
    JsonString body=e["content"].as<JsonString>();
    // Parsed strings are owned by doc. Explicitly borrow them for this small
    // canonical writer; forwarding JsonString's Copied flag would overflow it.
    canonicalEvent(canonical,e["pubkey"],timestamp,24133,tags.c_str(),JsonString(body.c_str(),body.size()));
    String encoded=writeJson(canonical);
    if(encoded.isEmpty()) return reject(__LINE__);
    sha256(encoded,digest);
    if(memcmp(digest,claimed,32)||!signing::verify(pub,digest,signature)) return reject(__LINE__);
    peer=e["pubkey"].as<String>();content=e["content"].as<String>();id=e["id"].as<String>();
    return content.length() && content.length()==strlen(content.c_str());
}
}
