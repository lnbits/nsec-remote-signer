#pragma once
#include <Arduino.h>
#include "relay_state.h"
namespace RelayWorker {
struct Event {
    enum Type { Request, Ack, Error } type = Error;
    uint32_t generation = 0, received = 0;
    uint64_t createdAt = 0;
    String peer, data;
    Relay::Completion completion = Relay::Completion::Response;
    bool accepted = false;
};
bool init();
void connect(const Nostr::RelayPool& relays, const String& publicKey);
unsigned connectedCount();
void stop();
void setAvailable(bool available);
void invalidate();
uint32_t generation();
bool connected();
bool wanted();
bool ready();
bool send(Nostr::Text& event, Relay::Completion completion, uint32_t generation);
Event* take(); // Caller owns it.
bool droppedEvents();
}
