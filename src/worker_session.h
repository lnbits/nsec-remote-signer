#pragma once
#include <atomic>
#include <stdint.h>
// Cross-task lifecycle. Command revisions prevent late callbacks from an old
// blocking connection attempt from reviving a stopped/reconfigured session.
class WorkerSession {
    std::atomic<bool> desired_{false}, available_{false}, connected_{false};
    std::atomic<uint32_t> epoch_{1}, revision_{1}, activeRevision_{0}, availabilityRevision_{0};
public:
    uint32_t request() {
        connected_ = false;
        uint32_t revision = revision_.fetch_add(1) + 1;
        epoch_.fetch_add(1); desired_ = true; return revision;
    }
    void stop() { desired_ = false; connected_ = false; revision_.fetch_add(1); epoch_.fetch_add(1); }
    void available(bool value) {
        if (available_.exchange(value) && !value) { connected_ = false; epoch_.fetch_add(1); availabilityRevision_.fetch_add(1); }
    }
    uint32_t availabilityRevision() const { return availabilityRevision_; }
    void invalidate() { epoch_.fetch_add(1); }
    void closed() { connected_ = false; invalidate(); }
    bool permits(uint32_t revision) const { return desired_ && available_ && revision_.load() == revision; }
    void connected(uint32_t revision) {
        if (permits(revision)) { activeRevision_ = revision; connected_ = true; }
    }
    bool connected() const { return connected_ && permits(activeRevision_.load()); }
    bool wanted() const { return desired_; }
    bool available() const { return available_; }
    uint32_t generation() const { return epoch_; }
};
class SingleFlight {
    std::atomic<bool> outstanding{false};
public:
    bool acquire() { return !outstanding.exchange(true); }
    void release() { outstanding = false; }
};
