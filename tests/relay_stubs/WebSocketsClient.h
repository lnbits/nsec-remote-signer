#pragma once
// Instrumented library boundary for testing the production RelaySocket adapter.
class WebSocketsClient {
protected:
    struct Client { bool connected = false; } _client;
    bool clientIsConnected(Client* c) { return c->connected; }
    void handleClientData() { ++reads; }
    void clientDisconnect(Client* c) { c->connected = false; ++closes; }
public:
    unsigned attempts = 0, reads = 0, closes = 0;
    unsigned interval = 500;
    bool heartbeat = true;
    void loop() { ++attempts; }
    void setReconnectInterval(unsigned value) { interval = value; }
    void disableHeartbeat() { heartbeat = false; }
    void simulateConnected(bool value) { _client.connected = value; }
};
