#pragma once
#include <cstring>

// Browsing a network must not replace the credentials used by recovery.
struct WiFiCredentials {
    char ssid[33]{};
    char password[65]{};
    char selectedSsid[33]{};

    void select(const char* network) {
        std::strncpy(selectedSsid, network, sizeof(selectedSsid) - 1);
        selectedSsid[sizeof(selectedSsid) - 1] = '\0';
    }
    void setConnection(const char* network, const char* secret) {
        // Callers may pass our own buffers when retrying the current network.
        char nextSsid[sizeof(ssid)]{};
        char nextPassword[sizeof(password)]{};
        std::strncpy(nextSsid, network, sizeof(nextSsid) - 1);
        std::strncpy(nextPassword, secret, sizeof(nextPassword) - 1);
        std::memcpy(ssid, nextSsid, sizeof(ssid));
        std::memcpy(password, nextPassword, sizeof(password));
        std::memset(nextPassword, 0, sizeof(nextPassword));
    }
};
