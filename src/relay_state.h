#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <memory>
#include <new>

// No Arduino dependencies: recovery deadlines are tested with a simulated clock.
namespace Relay {
constexpr uint32_t PING_INTERVAL = 5000;
constexpr uint32_t PONG_TIMEOUT = 15000;
constexpr uint32_t STABLE_CONNECTION = 60000;
constexpr uint32_t CONNECT_TIMEOUT = 30000;
constexpr uint32_t ACK_TIMEOUT = 30000;
constexpr uint32_t FRAGMENT_TIMEOUT = 30000;
constexpr size_t MAX_MESSAGE = 144 * 1024;
inline bool elapsed(uint32_t now, uint32_t since, uint32_t duration) {
    return uint32_t(now - since) >= duration;
}
class Connection {
public:
    enum Phase { Stopped, Waiting, Connecting, Connected };
    Phase phase = Stopped;
    uint32_t since = 0, retryDelay = 0, lastPing = 0, token = 0;
    unsigned failures = 0;
    bool awaitingPong = false;
    void request(uint32_t now) {
        if (phase != Stopped) return;
        phase = Waiting; since = now; retryDelay = 0; failures = 0;
    }
    void stop() { phase = Stopped; awaitingPong = false; }
    bool due(uint32_t now) const { return phase == Waiting && elapsed(now, since, retryDelay); }
    void begin(uint32_t now) { phase = Connecting; since = now; }
    void connected(uint32_t now) {
        phase = Connected; since = now; lastPing = now; awaitingPong = false;
    }
    void failed(uint32_t now) {
        if (phase == Stopped || phase == Waiting) return;
        if (phase == Connected && elapsed(now, since, STABLE_CONNECTION)) failures = 0;
        retryDelay = 5000u << (failures < 5 ? failures : 5);
        if (failures < 6) ++failures;
        phase = Waiting; since = now; awaitingPong = false;
    }
    bool connectExpired(uint32_t now) const {
        return phase == Connecting && elapsed(now, since, CONNECT_TIMEOUT);
    }
    bool pingDue(uint32_t now) const {
        return phase == Connected && !awaitingPong && elapsed(now, lastPing, PING_INTERVAL);
    }
    void pingSent(uint32_t now, uint32_t value) { lastPing = now; token = value; awaitingPong = true; }
    void pong(uint32_t value) { if (awaitingPong && value == token) awaitingPong = false; }
    bool pongExpired(uint32_t now) const {
        return phase == Connected && awaitingPong && elapsed(now, lastPing, PONG_TIMEOUT);
    }
};

enum class Completion { Response, SignedEvent, Connect };
struct Pending {
    char id[65] = {};
    uint32_t sent = 0;
    Completion completion = Completion::Response;
};
class Deliveries {
public:
    static constexpr size_t CAPACITY = 8;
    Pending entries[CAPACITY];
    bool full() const { for (const auto& e : entries) if (!e.id[0]) return false; return true; }
    int find(const char* id) const {
        for (size_t i = 0; i < CAPACITY; ++i)
            if (entries[i].id[0] && strcmp(entries[i].id, id) == 0) return int(i);
        return -1;
    }
    int add(const char* id, uint32_t now, Completion completion) {
        if (!id || strlen(id) != 64 || find(id) >= 0) return -1;
        for (size_t i = 0; i < CAPACITY; ++i) if (!entries[i].id[0]) {
            memcpy(entries[i].id, id, 65); entries[i].sent = now;
            entries[i].completion = completion; return int(i);
        }
        return -1;
    }
    void remove(size_t i) { entries[i] = Pending{}; }
    bool expired(size_t i, uint32_t now) const {
        return entries[i].id[0] && elapsed(now, entries[i].sent, ACK_TIMEOUT);
    }
    bool clear() {
        bool had = false;
        for (auto& e : entries) { had |= e.id[0] != 0; e = Pending{}; }
        return had;
    }
};

class Fragments {
    std::unique_ptr<uint8_t[]> buffer;
    size_t capacity = 0;
public:
    bool active = false;
    size_t size = 0;
    uint32_t started = 0;
    const uint8_t* data() const { return buffer.get(); }
    void reset() { buffer.reset(); capacity = size = 0; active = false; }
    bool expired(uint32_t now) const { return active && elapsed(now, started, FRAGMENT_TIMEOUT); }
    bool start(uint32_t now) {
        if (active) { reset(); return false; }
        active = true; started = now; return true;
    }
    bool append(const uint8_t* bytes, size_t count, uint32_t now) {
        if (!active || expired(now) || count > MAX_MESSAGE - size || (!bytes && count)) {
            reset(); return false;
        }
        size_t needed = size + count;
        if (needed > capacity) {
            size_t next = capacity ? capacity : 1024;
            while (next < needed) next = next > MAX_MESSAGE / 2 ? MAX_MESSAGE : next * 2;
            std::unique_ptr<uint8_t[]> fresh(new (std::nothrow) uint8_t[next]);
            if (!fresh) { reset(); return false; }
            if (size) memcpy(fresh.get(), buffer.get(), size);
            buffer = std::move(fresh); capacity = next;
        }
        if (count) memcpy(buffer.get() + size, bytes, count);
        size = needed; return true;
    }
};
}
