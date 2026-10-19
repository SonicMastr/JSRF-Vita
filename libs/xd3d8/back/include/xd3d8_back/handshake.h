#pragma once
// The recorder thread's handshake (spec M18-D4.6): how the front tells the back that packets are ready, how the back
// tells the front that it has run them, and how each sleeps without missing the other's news. The C++17 standard
// library only, so the portable check builds it with GCC and Clang and for ARM (plan Task T4.5).
//
// It is a Dekker pattern, and its order matters: ARMv7 and x86 both let a store pass a later load.
//   - The waker stores what it publishes (release), issues a sequentially consistent fence (dmb ish on ARMv7, mfence or
//     a locked instruction on x86), then reads the sleeper's flag, and posts the sleeper's semaphore when it is set.
//   - The sleeper sets its flag, issues the same fence, re-reads what the waker publishes, and sleeps only if it still
//     says there is nothing.
// Under that order, either the waker sees the flag or the sleeper sees the news. Every sleep is timed and rechecks its
// condition when it wakes.
//
// Lost wakes. A waker that read the sleeper's flag clear, and so did not post, records the value it had just
// published. A sleeper woken by its timeout reads that record before it clears its own flag, and counts a lost wake
// only when the record satisfies its condition. That is possible only if the fences are wrong: the sleeper's re-read
// missed the publication, so by the Dekker order the waker's read of the flag came after the sleeper set it. A post
// that was made and is late is a timeout wake, which is counted but not held to zero (spec M18-D0 rule 5 holds lost
// wakes to 0).
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "xd3d8_back/packet_ring.h"

namespace xd3d8::detail {

// One side's sleep: post() wakes it, wait() sleeps until a post or the timeout. A counting semaphore: posts that came
// while nobody waited make the next waits return at once (xplat semaphores in the recorder, condition variables in the
// tests).
struct Waker {
    void (*post)(void* ctx) = nullptr;
    bool (*wait)(void* ctx, uint32_t timeout_us) = nullptr;   // true when posted, false on the timeout
    void* ctx = nullptr;
};

class Handshake {
public:
    struct Config {
        uint32_t timeout_us = 1000;   // every sleep's limit (spec M18-D4.6: 1 ms; the stress test uses 2 s)
        uint32_t spin_us = 50;        // the back's idle spin before it sleeps, when it may spin
    };
    struct Counters {
        uint64_t check_points = 0;    // the front's publications
        uint64_t front_waits = 0;     // the front's waits for the back's progress, and their time
        uint64_t front_wait_ns = 0;
        uint64_t back_sleeps = 0;     // the back's sleeps on its semaphore
        uint64_t timeout_wakes = 0;   // sleeps that timed out with their condition already true
        uint64_t lost_wakes = 0;      // skipped posts that satisfied the sleeper (must stay 0)
    };

    // `front` is what the front sleeps on (the back posts it); `back` is what the back sleeps on.
    Handshake(const Waker& front, const Waker& back, const Config& config)
        : front_(front), back_(back), config_(config) {}
    Handshake(const Handshake&) = delete;
    Handshake& operator=(const Handshake&) = delete;

    // ---- The front ----
    // A check point: publishes `head` (how far the back may run) and wakes the back if it sleeps.
    void front_check_point(uint64_t head);
    // Waits until the back's progress reaches `progress`. It never spins: it posts the back unconditionally (a back
    // that sleeps between check points runs at once), then sleeps on its own semaphore.
    void front_wait_until(uint64_t progress);

    // ---- The back ----
    // Waits until the head passes `seen`, or stop() was called; returns the head it saw. With `may_spin` it spins up
    // to spin_us first (spec M18-D4.6: only with --thread-layout m18, where nothing else runs at its priority).
    uint64_t back_wait_for(uint64_t seen, bool may_spin);
    // After each packet: publishes the back's progress and wakes the front if it waits for no more than that.
    void back_published(uint64_t progress);

    uint64_t head() const { return head_.load(std::memory_order_acquire); }
    uint64_t progress() const { return progress_.load(std::memory_order_acquire); }

    // Ends the back's waits for good (teardown); the back finishes what is published, then stops.
    void stop();
    bool stopped() const { return stop_.load(std::memory_order_acquire); }

    // Any thread; each count is exact on its own thread and may lag on another.
    Counters counters() const;

    // PLANTED, tests only: the front reads the back's flag as clear without reading it, as a missing fence would let
    // it. The back then sleeps through a check point, wakes by its timeout, and must count a lost wake.
    void plant_front_reads_flag_clear(bool on) { planted_flag_clear_ = on; }

private:
    static uint64_t now_ns();

    Waker front_;
    Waker back_;
    Config config_;
    bool planted_flag_clear_ = false;
    std::atomic<uint64_t> head_{0};              // the front's publication
    std::atomic<uint64_t> progress_{0};          // the back's publication
    std::atomic<bool> back_sleeping_{false};     // the back's flag
    std::atomic<uint64_t> front_waiting_for_{0}; // the front's flag: the progress it sleeps for (0: not waiting)
    std::atomic<uint64_t> front_skipped_head_{0};      // the front's record: the last head it published unposted
    std::atomic<uint64_t> back_skipped_progress_{0};   // the back's record: the last progress it published unposted
    std::atomic<bool> stop_{false};
    // The front's counts and the back's (each written by its own thread only).
    std::atomic<uint64_t> check_points_{0}, front_waits_{0}, front_wait_ns_{0}, front_timeout_wakes_{0},
        front_lost_wakes_{0};
    std::atomic<uint64_t> back_sleeps_{0}, back_timeout_wakes_{0}, back_lost_wakes_{0};
};

// The ring and the handshake together, as the front and the back use them in `thread` mode (spec M18-D4.2, D4.3,
// D4.6): positions are the ring's byte counts. The front publishes only at check points; the back runs every packet it
// can see, then sleeps.
class RingChannel {
public:
    RingChannel(size_t ring_bytes, const Waker& front, const Waker& back, const Handshake::Config& config)
        : ring_(ring_bytes), handshake_(front, back, config) {}

    PacketRing& ring() { return ring_; }
    const PacketRing& ring() const { return ring_; }
    Handshake& handshake() { return handshake_; }
    const Handshake& handshake() const { return handshake_; }

    // ---- The front ----
    // Makes every committed packet visible and wakes the back if it sleeps.
    void check_point() {
        ring_.publish();
        handshake_.front_check_point(ring_.write_position());
    }
    // Waits until the back has released the ring up to byte `position` (a check point first, so it can).
    void wait_until_released(uint64_t position) {
        check_point();
        if (handshake_.progress() < position) handshake_.front_wait_until(position);
    }
    // Waits until `bytes` of the ring are free (a full ring's room wait).
    void wait_for_room(size_t bytes) {
        const uint64_t end = ring_.write_position() + bytes;
        wait_until_released(end > ring_.capacity() ? end - ring_.capacity() : 0);
    }
    // Waits until the back has run every packet (the oversize path, teardown).
    void wait_until_empty() { wait_until_released(ring_.write_position()); }

    // ---- The back ----
    // Runs packets as they become visible, `run(const PacketHeader&)` each, sleeping when there are none, until stop()
    // and nothing is left. The recorder thread's whole loop.
    template <typename Run>
    void back_loop(Run&& run, bool may_spin) {
        for (;;) {
            const PacketHeader* header = ring_.peek();
            if (!header) {
                if (handshake_.stopped() && handshake_.head() <= ring_.read_position()) return;
                handshake_.back_wait_for(ring_.read_position(), may_spin);
                continue;
            }
            run(*header);
            ring_.release();
            handshake_.back_published(ring_.read_position());
        }
    }
    // The back's loop ends once the ring is empty (teardown: after the front's last wait_until_empty).
    void stop() { handshake_.stop(); }

private:
    PacketRing ring_;
    Handshake handshake_;
};

}  // namespace xd3d8::detail
