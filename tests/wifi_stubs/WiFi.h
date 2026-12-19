#pragma once
#include <cassert>

enum { WIFI_SCAN_FAILED = -2, WIFI_SCAN_RUNNING = -1, WL_IDLE_STATUS = 0,
       WL_NO_SSID_AVAIL = 1, WL_CONNECTED = 3 };

struct TestWiFi {
    bool reconnect = true;
    bool joining = false;
    int station = WL_NO_SSID_AVAIL;
    int result = 0;
    int scans = 0;
    int disconnects = 0;

    bool getAutoReconnect() const { return reconnect; }
    void setAutoReconnect(bool value) { reconnect = value; }
    int status() const { return station; }
    int scanNetworks() {
        ++scans;
        return joining ? WIFI_SCAN_FAILED : result;
    }
    void disconnect(bool radioOff, bool eraseCredentials) {
        assert(!radioOff && !eraseCredentials);
        ++disconnects;
        joining = reconnect;
    }
};

static TestWiFi WiFi;
inline void delay(unsigned long) {}
