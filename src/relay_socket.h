#pragma once
#include <WebSocketsClient.h>

// ESP32's synchronous client normally combines polling and automatic reconnect.
// Keep attempts explicit so a disconnect cannot bypass the application's backoff.
// Close only outside callbacks: the library still owns the active receive frame.
class RelaySocket : public WebSocketsClient {
public:
    void attempt() {
        setReconnectInterval(0);
        disableHeartbeat();
        WebSocketsClient::loop(); // Exactly one TCP/TLS connection attempt.
    }
    void poll() {
        if (clientIsConnected(&_client)) handleClientData();
    }
    void closeTransport() { clientDisconnect(&_client); }
};
