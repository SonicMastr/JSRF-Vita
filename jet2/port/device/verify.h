// The check for writes no call announced: every resource in use is hashed again once every so many frames (the
// rotating verification), and one caught changed without notice is demoted, never to be trusted again.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::device {

// When a resource was last hashed. One per kept draw or texture.
struct Verify {
    uint32_t frame = 0;
};

// Which uses hash: each resource once every `interval` frames it is used in, their turns spread over the interval, so
// about 1/interval of what is in use is hashed each frame. A write no call announced is therefore used stale for at
// most interval - 1 frames. interval 1: every use ("all"); 0: never.
class Schedule {
public:
    explicit Schedule(unsigned interval = 32) : interval_(interval) {}
    void set_interval(unsigned interval) { interval_ = interval; }
    unsigned interval() const { return interval_; }
    void next_frame() { frame_++; }
    uint32_t frame() const { return frame_; }

    // The resource was hashed just now for another reason: its next turn comes within the interval.
    void start(Verify & verify) {
        verify.frame = frame_ - (interval_ > 1 ? phase_++ % interval_ : 0);
    }
    // Is it this use's turn? If so the caller hashes, and the turn is taken.
    bool due(Verify & verify) {
        if (!interval_) return false;
        if (interval_ > 1 && frame_ - verify.frame < interval_) return false;
        verify.frame = frame_;
        return true;
    }

private:
    unsigned interval_;
    uint32_t frame_ = 1;
    unsigned phase_ = 0;
};

// The resources caught changing without notice, by base address. Small and fixed: once full, further ones are not
// remembered and are only caught again by the verification.
class Demoted {
public:
    static constexpr size_t SLOTS = 1024;   // a power of two

    bool insert(uintptr_t address) {
        size_t at = slot(address);
        while (addresses_[at]) {
            if (addresses_[at] == address) return true;
            at = (at + 1) & (SLOTS - 1);
        }
        if (size_ >= SLOTS * 3 / 4) return false;   // the free slots end every search
        addresses_[at] = address;
        size_++;
        return true;
    }
    bool contains(uintptr_t address) const {
        if (!size_) return false;   // nothing demoted, as in every run without an unnoticed change: no probe
        for (size_t at = slot(address); addresses_[at]; at = (at + 1) & (SLOTS - 1))
            if (addresses_[at] == address) return true;
        return false;
    }
    void clear() {
        for (uintptr_t & address : addresses_) address = 0;
        size_ = 0;
    }
    size_t size() const { return size_; }

private:
    static size_t slot(uintptr_t address) { return (uint32_t(address >> 4) * 2654435761u) >> 22; }

    uintptr_t addresses_[SLOTS] = {};
    size_t size_ = 0;
};

}  // namespace jet2::device
