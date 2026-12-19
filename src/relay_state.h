#pragma once
#include <Nostr.h>

namespace Relay {
constexpr uint16_t SIGNER_KIND = 24133;
constexpr size_t MAX_MESSAGE = 144 * 1024;
constexpr size_t MAX_EVENT = MAX_MESSAGE - 10; // ["EVENT",...] added by Client::publish
enum class Completion { Response, SignedEvent, Connect };

// One signed response may produce several callbacks, in any order. Only one
// result should reach the approval UI, even if another relay rejects the event.
struct Receipts {
    Nostr::Delivery result = Nostr::Delivery::NotSent;
    uint32_t started = 0, acceptedAt = 0;
    void begin(uint32_t now) {
        result = Nostr::Delivery::NotSent;
        started = now;
    }
    void record(Nostr::Delivery next, uint32_t now) {
        using Nostr::Delivery;
        if (result == Delivery::Accepted) return;
        if (next == Delivery::Accepted) acceptedAt = now;
        if (next == Delivery::Accepted || next == Delivery::DeliveryUnknown ||
            result == Delivery::NotSent) result = next;
    }
    bool cancelPending(const Nostr::Stats& stats, uint32_t now) const {
        if (!stats.pendingResults) return false;
        // Release the sole publish slot after the other writes finish. Bound
        // the wait for an offline destination even if it never sends an OK.
        return (result == Nostr::Delivery::Accepted &&
                (!stats.liveTx || uint32_t(now - acceptedAt) >= 1500)) ||
               uint32_t(now - started) >= 30000;
    }
};

inline Nostr::Filter requests(const char* recipient) {
    Nostr::Filter filter(SIGNER_KIND);
    filter.tag = 'p';
    filter.tagValue = recipient;
    filter.limit = 0; // Never request stored signing commands on (re)connect.
    return filter;
}

inline bool fresh(uint64_t timestamp, uint64_t now) {
    return now >= 1577836800 && timestamp >= now - 300 && timestamp <= now + 60;
}

// The client verifies the ID, signature and filter before calling us. Keep the
// signer's longer replay window across reconnects as well as v2's own history.
class RequestHistory {
    char ids[32][65] = {};
    unsigned next = 0;
public:
    bool accept(const Nostr::Event& event, const char* recipient, uint64_t now) {
        if (event.kind != SIGNER_KIND || !event.hasTag("p", recipient) ||
            !fresh(event.createdAt, now) || !event.content || !*event.content ||
            !event.id || strlen(event.id) != 64) return false;
        for (const auto& id : ids) if (!strcmp(id, event.id)) return false;
        memcpy(ids[next], event.id, 65);
        next = (next + 1) % 32;
        return true;
    }
};
}
