#include "../src/client_policy_json.h"
#include "../src/client_metadata.h"
#include "../src/client_display.h"
#include <cassert>
#include <iostream>
int main() {
    ClientPolicies clients;std::string key(64,'a'),other(64,'b');
    assert(clients.add(key));assert(!clients.entries[0].automatic);
    assert(clients.find("a")==-1 && clients.find("")==-1 && clients.find(std::string(63,'a'))==-1);
    assert(clients.add(key,true) && !clients.entries[0].automatic && clients.count==1);
    assert(clients.allows(key,65535));clients.entries[0].kinds="0,1,24133";
    assert(clients.allows(key,0) && clients.allows(key,1) && clients.allows(key,24133) && !clients.allows(key,2));
    for(const auto& text:{",1","1,","-1"," 1","65536","1,,2","2x","000000"})assert(!ClientPolicies::parseKinds(text,1));
    std::string tooMany="1";for(int i=0;i<32;++i)tooMany+=",1";
    assert(!ClientPolicies::parseKinds(tooMany,1));
    assert(clients.add(other,true,"1") && clients.entries[1].automatic);
    assert(clients.remove(key) && clients.find(key)==-1 && clients.find(other)==0);
    assert(clients.entries[0].automatic && clients.entries[0].kinds=="1");
    for(unsigned i=0;i<29;++i) {auto k=std::string(62,'0')+"0123456789abcdef"[i/16]+"0123456789abcdef"[i%16];assert(clients.add(k));}
    assert(!clients.add(key) && clients.count==30);
    clients.migrateLegacy(std::string(64,'A')+"|a|"+other+"|"+std::string(64,'A')+"|");
    assert(clients.count==2 && clients.entries[0].key==key && clients.entries[0].automatic);
    assert(clients.entries[1].key==other && clients.entries[1].automatic);
    assert(clients.find("a")==-1);
    clients=ClientPolicies{};assert(clients.add(key) && clients.add(other));
    assert(clients.approveKind(key,1));
    assert(clients.automaticFor(key,1) && !clients.automaticFor(key,2) && !clients.automaticFor(other,1));
    assert(clients.entries[0].kinds.empty() && !clients.entries[0].automatic);
    assert(clients.approveKind(key,1) && clients.entries[0].automaticKinds=="1");
    clients.entries[0].kinds="2";assert(!clients.automaticFor(key,1) && !clients.approveKind(key,1));
    clients.entries[0].automatic=true;assert(!clients.automaticFor(key,1) && clients.automaticFor(key,2));
    clients.entries[0].kinds="";clients.entries[0].automatic=false;
    DynamicJsonDocument doc(24576);ClientPolicyStorage::write(doc,clients);
    std::string encoded;serializeJson(doc,encoded);ClientPolicies loaded;
    doc.clear();assert(!deserializeJson(doc,encoded));assert(ClientPolicyStorage::read(doc,loaded));
    assert(loaded.automaticFor(key,1) && !loaded.automaticFor(key,2) && !loaded.automaticFor(other,1));
    loaded.entries[0].automaticKinds="";assert(!loaded.automaticFor(key,1)); // reset
    // Existing structured records migrate without broadening approval rules.
    for(JsonObject record:doc.as<JsonArray>())record.remove("auto_kinds");
    assert(ClientPolicyStorage::read(doc,loaded));assert(!loaded.automaticFor(key,1));
    doc[0]["auto"]=true;assert(ClientPolicyStorage::read(doc,loaded));assert(loaded.automaticFor(key,65535));
    doc[0]["auto_kinds"]="1,,2";assert(!ClientPolicyStorage::read(doc,loaded) && loaded.count==0);
    // Per-kind grant is bounded and cannot change allowed-kind restrictions.
    clients=ClientPolicies{};assert(clients.add(key));
    for(unsigned i=0;i<32;++i)assert(clients.approveKind(key,i));
    assert(!clients.approveKind(key,32) && clients.entries[0].kinds.empty() && !clients.entries[0].automatic);
    // NIP-46 metadata is JSON inside params[3], never a permissions value.
    DynamicJsonDocument request(8192);
    auto params = request.createNestedArray("params");
    params.add(key); params.add(""); params.add("");
    params.add("{\"name\":\"Test Client\",\"url\":\"https://example.com\",\"image\":\"https://example.com/icon.png\"}");
    assert(ClientMetadata::name(request["params"][3]) == "Test Client");
    assert(ClientMetadata::name(request["params"][2]).empty());
    for (const auto& invalid : {"{", "[]", "null", "{}", "{\"name\":42}", "{\"name\":\"Line\\nBreak\"}",
                                "{\"name\":\"Null\\u0000Suffix\"}"}) {
        request["params"][3] = invalid;
        assert(ClientMetadata::name(request["params"][3]).empty());
    }
    request["params"][3] = 17;
    assert(ClientMetadata::name(request["params"][3]).empty());
    request["params"].as<JsonArray>().remove(3);
    assert(ClientMetadata::name(request["params"][3]).empty());
    std::string maxName(64, 'N');
    std::string maxMetadata = "{\"name\":\"" + maxName + "\"}";
    request["params"][3] = maxMetadata;
    assert(ClientMetadata::name(request["params"][3]) == maxName);
    request["params"][3] = "{\"name\":\"" + std::string(65, 'N') + "\"}";
    assert(ClientMetadata::name(request["params"][3]).empty());
    request["params"][3] = std::string(4097, 'x');
    assert(ClientMetadata::name(request["params"][3]).empty());

    clients = ClientPolicies{}; assert(clients.add(key, false, "1", ""));
    assert(!clients.connected(other, "Unknown client", 1793836800));
    assert(clients.find(other) == -1);
    assert(clients.connected(key, "Test Client", 1793836800));
    assert(clients.entries[0].name == "Test Client" && clients.entries[0].connectedAt == 1793836800);
    assert(!clients.automaticFor(key, 1) && !clients.allows(key, 2)); // Metadata cannot grant access.
    assert(clients.connected(key, "Updated Client", 1793923200));
    assert(clients.entries[0].connectedAt == 1793836800); // First connection is stable.
    assert(clients.rename(key, "My client"));
    assert(!clients.connected(key, "Remote rename", 1794009600));
    assert(clients.entries[0].name == "My client" && clients.entries[0].nameEdited);
    assert(!clients.rename(key, std::string(65, 'x')));
    assert(!clients.rename(key, "Line\nBreak"));
    ClientPolicyStorage::write(doc, clients);
    assert(!doc.overflowed());
    encoded.clear(); serializeJson(doc, encoded);
    doc.clear(); assert(!deserializeJson(doc, encoded));
    assert(ClientPolicyStorage::read(doc, loaded));
    assert(loaded.entries[0].name == "My client" && loaded.entries[0].nameEdited);
    assert(loaded.entries[0].connectedAt == 1793836800);
    assert(!loaded.automaticFor(key, 1) && !loaded.allows(key, 2));
    assert(loaded.rename(key, ""));
    assert(!loaded.connected(key, "Must not replace cleared name", 1794009600));
    assert(loaded.entries[0].name.empty());
    // Old structured and legacy records retain their permissions and unknown dates.
    for (const char* field : {"name", "name_edited", "connected_at"}) doc[0].remove(field);
    assert(ClientPolicyStorage::read(doc, loaded));
    assert(loaded.entries[0].name.empty() && loaded.entries[0].connectedAt == 0);
    assert(loaded.connected(key, "Legacy client", 1793923200));
    assert(loaded.entries[0].connectedAt == 1793923200);
    assert(ClientDisplay::connectedDate(0) == "Date unknown");
    assert(ClientDisplay::connectedDate(1793836800) == "Connected 2026-11-05 00:00 UTC");
    assert(ClientDisplay::connectedDate(1793836800 + 14 * 3600 + 23 * 60) == "Connected 2026-11-05 14:23 UTC");
    // Full-capacity client records still fit the existing NVS JSON allocation.
    clients = ClientPolicies{};
    std::string kinds = "65535"; for (unsigned i=1;i<32;++i) kinds += ",65535";
    for (unsigned i=0;i<30;++i) {
        std::string peer(64,'0'); peer[62]="0123456789abcdef"[i/16]; peer[63]="0123456789abcdef"[i%16];
        assert(clients.add(peer, false, kinds, kinds));
        assert(clients.connected(peer, maxName, 1793836800));
    }
    ClientPolicyStorage::write(doc, clients);
    assert(!doc.overflowed());
    assert(ClientPolicyStorage::read(doc, loaded) && loaded.count == 30);
    assert(loaded.entries[29].name == maxName);
    std::cout<<"PASS: client policy, legacy/structured migration, JSON persistence, kind isolation, restriction precedence and reset\n";
}
