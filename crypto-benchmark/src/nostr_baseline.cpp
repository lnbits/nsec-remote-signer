#include "../baseline/nostr/nostr.h"
#include "../baseline/nostr/nip44/nip44.h"
#include <vector>
// Instrument only explicit malloc/free calls in this translation unit.
// Reclaim its known leaked per-operation buffers AFTER timing and verification.
static std::vector<void*> temporaryAllocations;
static bool trackAllocations = false;
void benchTrack(bool enabled) { trackAllocations = enabled; }
void benchCleanup() {
    for (void* p : temporaryAllocations) ::free(p);
    temporaryAllocations.clear();
}
static void* trackedMalloc(size_t n) {
    void* p = ::malloc(n);
    if (trackAllocations && p) temporaryAllocations.push_back(p);
    return p;
}
static void trackedFree(void* p) {
    for (auto& entry : temporaryAllocations) if (entry == p) entry = nullptr;
    ::free(p);
}
// Keep message construction cost, but never emit sensitive baseline log content.
// Logging comparison writes equal-length placeholders to the USB serial sink.
bool benchLogOutput = false;
struct BenchmarkSerial {
    void print(const String& s) {
        if (!benchLogOutput) return;
        for (size_t i=0;i<s.length();++i) Serial.write('.');
    }
    void print(const char* s) { print(String(s)); }
    void print(unsigned long n) { print(String(n)); }
    void print(unsigned int n) { print(String(n)); }
    void println(const String& s) { print(s); if (benchLogOutput) Serial.println(); }
    void println(const char* s) { println(String(s)); }
    void println(unsigned int n) { println(String(n)); }
};
static BenchmarkSerial benchmarkSerial;
#undef Serial
#define Serial benchmarkSerial
#define malloc trackedMalloc
#define free trackedFree
#include "../baseline/nostr/nostr.cpp"
#undef malloc
#undef free
#undef Serial
void benchResetCaches() {
    for (auto& e : nostr::keyCache) {
        delete e.privateKey; delete e.publicKey;
        e.privateKey = nullptr; e.publicKey = nullptr; e.keyHex = "";
    }
    nostr::keyCacheInitialized = false;
    nostr::keyCacheIndex = 0;
    nostr::ecdhCacheInitialized = false;
    nostr::ecdhCacheIndex = 0;
}
