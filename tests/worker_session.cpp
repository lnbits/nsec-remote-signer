#include "worker_session.h"
#include <cassert>
#include <thread>
#include <vector>
#include <iostream>
int main() {
    WorkerSession session;
    session.available(true);
    auto first = session.request();
    auto generation = session.generation();
    session.connected(first); assert(session.connected());
    session.stop(); assert(!session.connected());
    session.connected(first); assert(!session.connected()); // Late TLS completion cannot revive it.
    auto second = session.request(); assert(second != first);
    session.connected(first); assert(!session.connected());
    session.connected(second); assert(session.connected());
    assert(generation != session.generation());
    generation = session.generation(); session.invalidate();
    assert(generation != session.generation() && session.connected()); // Cancel work, keep transport.
    generation = session.generation(); session.available(false);
    assert(!session.connected() && generation != session.generation());
    session.available(true); assert(!session.connected());
    session.connected(second); assert(session.connected());
    session.closed(); assert(!session.connected());
    SingleFlight flight;
    assert(flight.acquire()); assert(!flight.acquire()); flight.release();
    // Simultaneous producers can never admit more than one outstanding payload.
    std::atomic<int> winners{0};
    std::vector<std::thread> producers;
    for (int i = 0; i < 16; ++i) producers.emplace_back([&] { if (flight.acquire()) ++winners; });
    for (auto& thread : producers) thread.join();
    assert(winners == 1); flight.release(); assert(flight.acquire());
    std::cout << "PASS: worker session invalidation, stale callbacks, pause/resume and concurrent admission\n";
}
