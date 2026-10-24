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
// One post outstanding (spec M19, the p21 and p24 device runs). The PS Vita stops the process when a semaphore is
// signalled past its maximum (SDL creates it at 255), and a sleeper that is not scheduled for a while kept being posted:
// the back after every packet, the front at every forced check point and wait. So each semaphore has a pending flag. A
// waker posts only when its exchange sets the flag; the sleeper clears it each time its wait returns, before it checks
// its condition again. A waker that finds a post pending skips its own: the pending one wakes the sleeper, or, when its
// wait already returned and the clear comes after the waker's exchange, the sleeper's recheck (after the clear, so after
// the waker's publication) sees the news. A semaphore holds a post or two at most.
//
// Lost wakes. A waker that read the sleeper's flag clear, and so did not post, records the value it had just
// published. A sleeper woken by its timeout reads that record before it clears its own flag, and counts a lost wake
// only when the record satisfies its condition. That is possible only if the fences are wrong: the sleeper's re-read
// missed the publication, so by the Dekker order the waker's read of the flag came after the sleeper set it. A post
// that was made and is late is a timeout wake, which is counted but not held to zero (spec M18-D0 rule 5 holds lost
// wakes to 0).
//
// Batched wakes (spec M18-D4.6). A post is a system call on the front's thread (a futex on Linux, a kernel semaphore on
// the Vita), and the back, which outruns the front, sleeps between most draws: posting at every draw's check point cost
// the front as much as its copies (the front-cost PC profile). So a check point that is not forced posts a sleeping back
// only when at least Config::wake_bytes are unread (head less the back's progress); it holds the post otherwise and
// counts it. A held post is not a skipped one: the front read the flag set, so the lost-wake record is not touched, and
// the back runs the packets at the next check point that posts, the next forced one (Present, every wait of the front),
// or its own timeout (a timeout wake). Forced check points and the front's waits post as before.
//
// Cache lines. The front and the back each write their fields on lines of their own (kCacheLine, packet_ring.h): what
// the front writes at every check point, what it writes around its waits, what the back writes after every packet, and
// what it writes around its sleeps.
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <utility>

#include "xd3d8_back/packet_ring.h"

// MSVC's C4324 (a struct padded because of an alignment specifier): the padding is the point, as in packet_ring.h.
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4324)
#endif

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
        // Batched wakes: a check point that is not forced posts a sleeping back only when head - progress is at least
        // this (bytes, in the ring channel); 0 makes every check point post a sleeping back.
        uint64_t wake_bytes = 0;
    };
    struct Counters {
        uint64_t check_points = 0;    // the front's publications
        uint64_t posts = 0;           // check points that found the back asleep and posted it
        uint64_t held_posts = 0;      // check points that found it asleep with less than wake_bytes unread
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
    // A check point: publishes `head` (how far the back may run) and wakes the back if it sleeps: always when `force`,
    // otherwise only once wake_bytes are unread (batched wakes, above).
    void front_check_point(uint64_t head, bool force = true);
    // Waits until the back's progress reaches `progress`. It never spins: it posts the back unconditionally (a back
    // that sleeps between check points runs at once), then sleeps on its own semaphore.
    void front_wait_until(uint64_t progress);

    // ---- The back ----
    // Waits until the head passes `seen`, or stop() was called; returns the head it saw. With `may_spin` it spins up
    // to spin_us first (spec M18-D4.6: only with --thread-layout m18, where nothing else runs at its priority).
    uint64_t back_wait_for(uint64_t seen, bool may_spin);
    // After each packet: publishes the back's progress and wakes the front if it waits for no more than that.
    void back_published(uint64_t progress);

    // Whether the front sleeps or is about to sleep for the back's progress (a relaxed read of the front's own line,
    // which it writes only around a wait): the back publishes at once, packet by packet, while it is true.
    bool front_waiting() const { return front_waiting_for_.load(std::memory_order_relaxed) != 0; }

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
    // A post of the back's or the front's semaphore unless one is pending; true when it posted.
    bool post_back();
    bool post_front();
    // A count only its own thread writes: a load and a store, not an atomic read-modify-write (an ldrexd/strexd loop
    // on ARMv7).
    static void bump(std::atomic<uint64_t>& count, uint64_t by = 1) {
        count.store(count.load(std::memory_order_relaxed) + by, std::memory_order_relaxed);
    }

    // Read-mostly: set when made, then only read (stop_ once, at teardown).
    Waker front_;
    Waker back_;
    Config config_;
    bool planted_flag_clear_ = false;
    std::atomic<bool> stop_{false};
    // The front's line, written at every check point: its publication, the record of its last post skipped because the
    // flag was clear (the last head it published unposted), and its counts.
    alignas(kCacheLine) std::atomic<uint64_t> head_{0};
    std::atomic<uint64_t> front_skipped_head_{0};
    std::atomic<uint64_t> check_points_{0}, posts_{0}, held_posts_{0};
    // The front's waits: its flag (the progress it sleeps for; 0: not waiting), which the back reads after every
    // packet, and the waits' counts, written only around a wait.
    alignas(kCacheLine) std::atomic<uint64_t> front_waiting_for_{0};
    std::atomic<bool> front_post_pending_{false};   // the back sets it when it posts the front, the front clears it
    std::atomic<uint64_t> front_waits_{0}, front_wait_ns_{0}, front_timeout_wakes_{0}, front_lost_wakes_{0};
    // The back's line, written after every packet: its publication, and the record of its last post skipped (the last
    // progress it published unposted).
    alignas(kCacheLine) std::atomic<uint64_t> progress_{0};
    std::atomic<uint64_t> back_skipped_progress_{0};
    // The back's sleep: its flag, which the front reads at every check point, and the sleeps' counts.
    alignas(kCacheLine) std::atomic<bool> back_sleeping_{false};
    std::atomic<bool> back_post_pending_{false};    // the front sets it when it posts the back, the back clears it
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
    // Makes every committed packet visible and wakes the back if it sleeps: always when `force`, otherwise once the
    // configuration's wake_bytes are unread (batched wakes).
    void check_point(bool force = true) {
        ring_.publish();
        handshake_.front_check_point(ring_.write_position(), force);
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
    //
    // Batched publication (spec M22-D1): the back gives packets back and publishes its progress once every
    // kPublishBatch packets, when it runs out of packets, when the front waits for its progress, and before a packet
    // `may_block` names (the ones that wait on the frame queue), instead of after each packet: a release and a fence
    // (a dmb each on the Cortex-A9) five times a packet were 1.4 ms a frame of the recorder at heavy. A front that
    // starts to wait while the back is mid-batch waits for at most kPublishBatch packets more (it posted the back
    // first, and its wait times out and looks again).
    static constexpr uint32_t kPublishBatch = 16;
    template <typename Run, typename MayBlock>
    void back_loop(Run&& run, bool may_spin, MayBlock&& may_block) {
        uint32_t pending = 0;   // packets run and released to the ring's own copy, not yet published
        for (;;) {
            const PacketHeader* header = ring_.peek();
            if (!header) {
                if (pending != 0) {
                    publish_progress();
                    pending = 0;
                    continue;   // packets may have been published meanwhile
                }
                if (handshake_.stopped() && handshake_.head() <= ring_.read_position()) return;
                handshake_.back_wait_for(ring_.read_position(), may_spin);
                continue;
            }
            if (pending != 0 && may_block(*header)) {
                publish_progress();
                pending = 0;
            }
            run(*header);
            ring_.release_deferred();
            if (++pending >= kPublishBatch || handshake_.front_waiting()) {
                publish_progress();
                pending = 0;
            }
        }
    }
    template <typename Run>
    void back_loop(Run&& run, bool may_spin) {
        back_loop(std::forward<Run>(run), may_spin, [](const PacketHeader&) { return false; });
    }
    // The back's loop ends once the ring is empty (teardown: after the front's last wait_until_empty).
    void stop() { handshake_.stop(); }

private:
    // The ring's released packets and the back's progress, published together.
    void publish_progress() {
        ring_.flush_released();
        handshake_.back_published(ring_.own_read_position());
    }

    PacketRing ring_;
    Handshake handshake_;
};

}  // namespace xd3d8::detail

#if defined(_MSC_VER)
#pragma warning(pop)
#endif
