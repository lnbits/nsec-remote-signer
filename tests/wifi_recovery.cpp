#include "wifi_recovery.h"
#include "worker_session.h"
#include "relay_state.h"
#include <cassert>
#include <iostream>
int main() {
    WiFiRecovery wifi;
    assert(!wifi.due(100000, false, false, false));
    wifi.enable(0);
    assert(!wifi.due(29999, false, false, false));
    assert(wifi.due(30000, false, false, false));
    assert(!wifi.due(30000, false, false, true)); // Never pile up queued attempts.
    wifi.scheduled(30000);
    assert(!wifi.due(89999, false, false, false));
    assert(wifi.due(90000, false, false, false)); wifi.scheduled(90000);
    assert(!wifi.due(209999, false, false, false));
    assert(wifi.due(210000, false, false, false)); wifi.scheduled(210000);
    // A simulated full day without an access point never exhausts the retry budget.
    for (uint32_t t = 330000; t < 86400000; t += 120000) {
        assert(wifi.due(t, false, false, false)); wifi.scheduled(t);
    }
    assert(!wifi.due(86400000, true, false, false)); // Router returns.
    assert(!wifi.due(86400001, false, false, false));
    assert(wifi.due(86430001, false, false, false)); // New outage resets to 30s.
    assert(!wifi.due(86430002, false, true, false)); // AP/scan/settings pause.
    assert(!wifi.due(90000000, false, false, false)); // Grace period after resuming.
    assert(wifi.due(90030000, false, false, false));
    wifi.stop(); assert(!wifi.due(100000000, false, false, false));
    wifi.enable(0xfffffff0u);
    assert(!wifi.due(29983, false, false, false));
    assert(wifi.due(29984, false, false, false));

    WorkerSession session;
    Relay::Connection relay;
    session.available(true); auto revision = session.request();
    relay.request(0); relay.begin(0); relay.connected(1); session.connected(revision);
    auto observed = session.availabilityRevision();
    session.available(false); session.available(true); // Entire outage during blocked socket call.
    assert(session.wanted() && !session.connected());
    assert(session.availabilityRevision() != observed); // Loss cannot be missed by worker.
    session.closed(); relay.failed(2);
    assert(relay.due(5002)); relay.begin(5002); relay.connected(5003); session.connected(revision);
    assert(session.connected()); // Same relay intent recovers without a new UI notification.
    session.stop(); session.available(false); session.available(true); session.connected(revision);
    assert(!session.connected() && !session.wanted()); // Explicit stop still stays stopped.
    std::cout << "PASS: day-long WiFi recovery, capped retry, pause/stop, rollover and brief-outage relay recovery\n";
}
