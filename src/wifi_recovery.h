#pragma once
#include <stdint.h>
// Main-task policy; WiFi operations themselves run on the WiFi worker.
class WiFiRecovery {
    bool enabled_ = false, timing_ = false, immediate_ = false;
    uint32_t since_ = 0, interval_ = 30000;
public:
    void enable(uint32_t now) { immediate_ = false; enabled_ = true; timing_ = true; since_ = now; interval_ = 30000; }
    void stop() { enabled_ = false; timing_ = false; immediate_ = false; }
    // Settings may finish while the scan worker is still busy. Keep this intent
    // until it can be queued, or until the existing connection is healthy.
    void resume() { if (enabled_) immediate_ = true; }
    bool due(uint32_t now, bool connected, bool suspended, bool queued) {
        if (!enabled_) return false;
        if (connected) { immediate_ = false; timing_ = false; interval_ = 30000; return false; }
        if (suspended) { timing_ = false; return false; }
        if (!timing_) { timing_ = true; since_ = now; }
        return !queued && (immediate_ || uint32_t(now - since_) >= interval_);
    }
    void scheduled(uint32_t now) {
        immediate_ = false;
        since_ = now;
        interval_ = interval_ < 120000 ? interval_ * 2 : 120000;
    }
};
