#include "wifi_recovery.h"
#include "wifi_credentials.h"
#include "wifi_scan.h"
#include "worker_session.h"
#include <cassert>
#include <iostream>
int main() {
    // An unavailable saved AP keeps Arduino's auto-reconnect busy, blocking scans.
    WiFi.joining = true;
    WiFi.result = 6;
    assert(WiFiManager::scanWithRetry() == 6);
    assert(WiFi.scans == 2 && WiFi.disconnects == 1 && WiFi.reconnect);
    assert(WiFiManager::scanMessage(6) == nullptr);
    assert(WiFiManager::scanWithRetry() == 6);
    assert(WiFi.scans == 3 && WiFi.disconnects == 1);
    // Neither an established link nor a station awaiting DHCP should be dropped.
    for (int status : {WL_CONNECTED, WL_IDLE_STATUS}) {
        WiFi = TestWiFi{};
        WiFi.station = status;
        WiFi.result = WIFI_SCAN_FAILED;
        assert(WiFiManager::scanWithRetry() == WIFI_SCAN_FAILED);
        assert(WiFi.scans == 2 && WiFi.disconnects == 0 && WiFi.reconnect);
    }
    WiFi = TestWiFi{};
    WiFi.reconnect = false;
    assert(WiFiManager::scanWithRetry() == 0);
    assert(WiFi.scans == 1 && WiFi.disconnects == 0 && !WiFi.reconnect);
    assert(std::strcmp(WiFiManager::scanMessage(0), WiFiManager::scanMessage(WIFI_SCAN_FAILED)) != 0);

    WiFiCredentials credentials;
    credentials.setConnection("saved-network", "saved-password");
    credentials.select("another-network");
    assert(std::strcmp(credentials.ssid, "saved-network") == 0);
    assert(std::strcmp(credentials.password, "saved-password") == 0);
    // Cancelling password entry or returning to the list leaves recovery intact.
    credentials.select("third-network");
    assert(std::strcmp(credentials.ssid, "saved-network") == 0);
    assert(std::strcmp(credentials.password, "saved-password") == 0);
    // Only an explicit Connect replaces the recovery target.
    credentials.setConnection(credentials.selectedSsid, "new-password");
    assert(std::strcmp(credentials.ssid, "third-network") == 0);
    assert(std::strcmp(credentials.password, "new-password") == 0);
    credentials.setConnection(credentials.ssid, credentials.password);
    assert(std::strcmp(credentials.ssid, "third-network") == 0);
    assert(std::strcmp(credentials.password, "new-password") == 0);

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

    // Settings -> scan -> Back must resume immediately, not after a 30s grace period.
    WiFiRecovery settings;
    settings.enable(0);
    assert(!settings.due(1000, true, false, false));
    assert(!settings.due(2000, false, true, false)); // Scan/settings pause.
    settings.resume();
    assert(settings.due(2001, false, false, false));
    // Keep the resume intent if Back was pressed before the scan completed.
    assert(!settings.due(2002, false, true, false));
    assert(settings.due(2003, false, false, false));
    assert(!settings.due(2004, false, false, true)); // Already queued; do not pile up.
    assert(settings.due(2005, false, false, false)); // Queue failure may be retried.
    settings.scheduled(2005);
    assert(!settings.due(2006, false, false, false)); // Intent consumed once queued.
    // Merely browsing WiFi while connected must not force a reconnect.
    settings.resume();
    assert(!settings.due(3000, true, false, false));
    assert(!settings.due(3001, false, false, false)); // Old resume cannot leak into a later outage.
    // Returning from password editing to the list is still suspended.
    settings.resume();
    assert(!settings.due(4000, false, true, false));
    assert(settings.due(5000, false, false, false)); // Final Back to main menu.
    // A newly chosen connection supersedes any pending resume.
    settings.enable(6000);
    assert(!settings.due(6001, false, false, false));
    // Explicit disconnect/AP mode must remain stopped even after leaving settings.
    settings.stop(); settings.resume();
    assert(!settings.due(1000000, false, false, false));
    settings.enable(0xfffffff0u); settings.resume();
    assert(settings.due(5, false, false, false));

    WorkerSession session;
    session.available(true); auto revision = session.request();
    session.connected(revision);
    auto observed = session.availabilityRevision();
    session.available(false); session.available(true); // Entire outage during blocked socket call.
    assert(session.wanted() && !session.connected());
    assert(session.availabilityRevision() != observed); // Loss cannot be missed by worker.
    session.closed();
    session.connected(revision); // v2 restored its socket and subscription.
    assert(session.connected()); // Same relay intent recovers without a new UI notification.
    session.stop(); session.available(false); session.available(true); session.connected(revision);
    assert(!session.connected() && !session.wanted()); // Explicit stop still stays stopped.
    std::cout << "PASS: WiFi scans, day-long recovery, capped retry, settings resume, pause/stop, rollover and brief-outage relay recovery\n";
}
