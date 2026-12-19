#pragma once
#include <WiFi.h>

namespace WiFiManager {
    // Run on the WiFi worker. Arduino's automatic retries run independently of
    // our recovery timer and can keep the radio busy joining a missing AP.
    inline int scanWithRetry() {
        const bool autoReconnect = WiFi.getAutoReconnect();
        WiFi.setAutoReconnect(false);
        int count = WiFi.scanNetworks();
        if (count == WIFI_SCAN_FAILED) {
            // Only cancel an unfinished join. Preserve an existing association
            // (including DHCP), the AP interface and the stored credentials.
            const auto status = WiFi.status();
            if (status != WL_CONNECTED && status != WL_IDLE_STATUS) {
                WiFi.disconnect(false, false);
            }
            delay(200);
            count = WiFi.scanNetworks();
        }
        WiFi.setAutoReconnect(autoReconnect);
        return count;
    }

    inline const char* scanMessage(int count) {
        if (count < 0) return "WiFi scan failed. Tap Scan to retry.";
        if (count == 0) return "No networks found. Tap Scan to try again.";
        return nullptr;
    }
}
