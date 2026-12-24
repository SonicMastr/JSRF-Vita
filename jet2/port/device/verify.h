// The check for writes no call announced: every resource in use is hashed again once every so many frames (the
// rotating verification), and one caught changed without notice is demoted, never to be trusted again.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace jet2::device {

// When a resource was last hashed and how long it waits for its next turn. One per kept draw or texture.
struct Verify {
    uint32_t frame = 0;
    uint32_t wait = 0;   // frames; 0: the schedule's interval
};

// Which uses hash: each resource once every `interval` frames it is used in, their turns spread over the interval, so
// about 1/interval of what is in use is hashed each frame. interval 1: every use ("all"); 0: never.
//
// A resource that keeps passing waits twice as long each time, up to `longest` frames: the hashing reads a megabyte
// a frame at the interval alone, through the one second-level cache the four cores share, and with it off the game
// thread ran a millisecond a frame faster (runs m30j j1-j3, jet2.out/opt/device-results-2026-12-22.md). Nearly all of
// what is hashed never changes after it is made. A write no call announced is therefore used stale for at most
// interval - 1 frames in a resource not yet checked, and at most longest - 1 in one that has passed its checks; the
// four-word sample taken at every use (fast_hash.h) still catches at once any write that reaches one of its words.
class Schedule {
public:
    explicit Schedule(unsigned interval = 32, unsigned longest = 0) : interval_(interval), longest_(longest) {}
    void set_interval(unsigned interval) { interval_ = interval; }
    // The longest wait of a resource that keeps passing; at or below the interval: every wait is the interval.
    void set_longest(unsigned longest) { longest_ = longest; }
    unsigned interval() const { return interval_; }
    unsigned longest() const { return longest_; }
    void next_frame() { frame_++; }
    uint32_t frame() const { return frame_; }

    // The resource was hashed just now for another reason (it is new, or was written with notice): its next turn
    // comes within the interval.
    void start(Verify & verify) {
        verify.frame = frame_ - (interval_ > 1 ? phase_++ % interval_ : 0);
        verify.wait = 0;
    }
    // The frame from which due() would take this resource's turn (compared as a signed distance from frame()); far in
    // the future without turns. For a copy of an entry that must know when to go back to it (kept_table.h).
    uint32_t next_turn(const Verify & verify) const {
        if (!interval_) return frame_ + 0x40000000u;
        if (interval_ == 1) return frame_;
        return verify.frame + (verify.wait ? verify.wait : interval_);
    }
    // Is it this use's turn? If so the caller hashes, and the turn is taken.
    bool due(Verify & verify) {
        if (!interval_) return false;
        if (interval_ == 1) {
            verify.frame = frame_;
            return true;
        }
        const uint32_t wait = verify.wait ? verify.wait : interval_;
        if (frame_ - verify.frame < wait) return false;
        verify.frame = frame_;
        if (wait < longest_) {
            // Its turns so far found nothing (a resource caught changed leaves the schedule): the next wait is twice
            // as long. Every second resource takes one more turn after the old wait first, or those that had their
            // turns within one interval would have them within that same interval of every longer wait.
            const uint32_t longer = wait * 2 < longest_ ? wait * 2 : longest_;
            verify.wait = longer;
            if (phase_++ & 1) verify.frame -= longer - wait;
        }
        return true;
    }

private:
    unsigned interval_;
    unsigned longest_;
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
