#include "relay_socket.h"
#include <cassert>
#include <iostream>
int main() {
    RelaySocket socket;
    for (int i = 0; i < 100; ++i) socket.poll();
    assert(socket.attempts == 0 && socket.reads == 0);
    socket.attempt();
    assert(socket.attempts == 1 && socket.interval == 0 && !socket.heartbeat);
    socket.simulateConnected(true); socket.poll();
    assert(socket.reads == 1 && socket.attempts == 1);
    socket.simulateConnected(false); socket.poll();
    assert(socket.reads == 1 && socket.attempts == 1);
    socket.closeTransport(); socket.poll();
    assert(socket.closes == 1 && socket.attempts == 1);
    std::cout << "PASS: socket polling never attempts a reconnect; explicit attempt and close boundaries\n";
}
