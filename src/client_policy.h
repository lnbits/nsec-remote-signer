#pragma once
#include <array>
#include <string>
#include <stdint.h>
#include <cstdio>
// Main-task owned. Exact identifiers; fail closed on malformed restrictions.
class ClientPolicies {
public:
    static constexpr size_t CAPACITY=30, MAX_KINDS=32, MAX_NAME_BYTES=64;
    struct Client {
        std::string key, kinds, automaticKinds, name;
        bool automatic=false, nameEdited=false;
        uint32_t connectedAt=0;
    };
    std::array<Client,CAPACITY> entries{};
    size_t count=0;
    static bool validName(const std::string& name) {
        if (name.size() > MAX_NAME_BYTES) return false;
        for (unsigned char c : name) if (c < 32 || c == 127) return false;
        return true;
    }
    bool connected(const std::string& key, const std::string& name, uint32_t timestamp) {
        int i = find(key); if (i < 0) return false;
        auto& client = entries[i];
        bool changed = false;
        if (!client.nameEdited && !name.empty() && validName(name) && client.name != name) {
            client.name = name; changed = true;
        }
        if (!client.connectedAt && timestamp) { client.connectedAt = timestamp; changed = true; }
        return changed;
    }
    bool rename(const std::string& key, const std::string& name) {
        int i = find(key); if (i < 0 || !validName(name)) return false;
        if (entries[i].name != name) { entries[i].name = name; entries[i].nameEdited = true; }
        return true;
    }
    static bool validKey(const std::string& key) {
        if(key.size()!=64) return false;
        for(char c:key) if(!((c>='0'&&c<='9')||(c>='a'&&c<='f'))) return false;
        return true;
    }
    static bool parseKinds(const std::string& text,uint16_t kind,bool* matches=nullptr) {
        if(matches) *matches=text.empty();
        if(text.empty()) return true;
        size_t offset=0, count=0;
        while(offset<text.size()) {
            unsigned value=0, digits=0;
            while(offset<text.size() && text[offset]!=',') {
                char c=text[offset++];
                if(c<'0'||c>'9'||++digits>5) return false;
                value=value*10+c-'0'; if(value>65535) return false;
            }
            if(!digits||++count>MAX_KINDS) return false;
            if(matches && value==kind) *matches=true;
            if(offset<text.size() && ++offset==text.size()) return false;
        }
        return true;
    }
    int find(const std::string& key) const {
        if(!validKey(key)) return -1;
        for(size_t i=0;i<count;++i) if(entries[i].key==key) return i;
        return -1;
    }
    bool add(const std::string& key,bool automatic=false,const std::string& kinds="",const std::string& automaticKinds="") {
        if(!validKey(key)||!parseKinds(kinds,0)||!parseKinds(automaticKinds,0)) return false;
        if(find(key)>=0) return true;
        if(count==CAPACITY) return false;
        entries[count].key=key;entries[count].kinds=kinds;entries[count].automatic=automatic;entries[count].automaticKinds=automaticKinds;++count;return true;
    }
    void migrateLegacy(const std::string& list) {
        count=0;entries={};size_t start=0;
        while(start<list.size()) {
            size_t end=list.find('|',start);if(end==std::string::npos)end=list.size();
            std::string key=list.substr(start,end-start);
            for(char& c:key)if(c>='A' && c<='F')c+=('a'-'A');
            add(key,true);start=end+1;
        }
    }
    bool allows(const std::string& key,uint16_t kind) const {
        int i=find(key);bool matches=false;
        return i>=0 && parseKinds(entries[i].kinds,kind,&matches) && matches;
    }
    bool automaticFor(const std::string& key,uint16_t kind) const {
        int i=find(key);if(i<0 || !allows(key,kind))return false;
        if(entries[i].automatic)return true;
        bool matches=false;
        return !entries[i].automaticKinds.empty() && parseKinds(entries[i].automaticKinds,kind,&matches) && matches;
    }
    bool approveKind(const std::string& key,uint16_t kind) {
        int i=find(key);if(i<0 || !allows(key,kind))return false;
        bool present=false;parseKinds(entries[i].automaticKinds,kind,&present);
        if(!entries[i].automaticKinds.empty() && present)return true;
        char value[6];snprintf(value,sizeof(value),"%u",unsigned(kind));
        std::string next=entries[i].automaticKinds;
        if(!next.empty())next+=',';next+=value;
        if(!parseKinds(next,kind))return false;
        entries[i].automaticKinds=next;return true;
    }
    bool remove(const std::string& key) {
        int i=find(key);if(i<0)return false;
        for(size_t j=i+1;j<count;++j) entries[j-1]=entries[j];
        entries[--count]=Client{};return true;
    }
};
