#include "../src/client_policy_json.h"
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
    std::cout<<"PASS: client policy, legacy/structured migration, JSON persistence, kind isolation, restriction precedence and reset\n";
}
