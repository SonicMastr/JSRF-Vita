// The recorder thread's handshake (spec M18-D4.6; handshake.h states the protocol and why it counts only real lost
// wakes).
#include "xd3d8_back/handshake.h"

#include <chrono>

namespace xd3d8::detail {

uint64_t Handshake::now_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                        std::chrono::steady_clock::now().time_since_epoch())
                        .count());
}

// One post outstanding at most per semaphore (handshake.h): a waker posts only when it is the one that sets the pending
// flag, and the sleeper clears it each time its wait returns, before it checks its condition again.
bool Handshake::post_back() {
    if (back_post_pending_.exchange(true, std::memory_order_seq_cst)) return false;
    back_.post(back_.ctx);
    return true;
}
bool Handshake::post_front() {
    if (front_post_pending_.exchange(true, std::memory_order_seq_cst)) return false;
    front_.post(front_.ctx);
    return true;
}

void Handshake::front_check_point(uint64_t head, bool force) {
    bump(check_points_);
    // Publish, then the fence, then read the sleeper's flag: the store must not pass the load (handshake.h).
    head_.store(head, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const bool sleeping = !planted_flag_clear_ && back_sleeping_.load(std::memory_order_relaxed);
    if (!sleeping) {
        // The skipped post's record, which a back woken by its timeout checks (handshake.h).
        front_skipped_head_.store(head, std::memory_order_release);
        return;
    }
    // Batched wakes (handshake.h): the back sleeps; with less than wake_bytes unread, hold the post. The back's progress
    // is the position it went to sleep at, so head less it is what the back would run now.
    if (!force && config_.wake_bytes != 0 && head - progress_.load(std::memory_order_acquire) < config_.wake_bytes) {
        bump(held_posts_);
        return;
    }
    if (post_back()) bump(posts_);
}

void Handshake::front_wait_until(uint64_t target) {
    if (progress_.load(std::memory_order_acquire) >= target) return;
    const uint64_t start = now_ns();
    bump(front_waits_);
    // The back may be asleep between check points: wake it, never spin (spec M18-D4.6); a post still outstanding
    // wakes it as well.
    post_back();
    for (;;) {
        front_waiting_for_.store(target, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (progress_.load(std::memory_order_acquire) >= target) {
            front_waiting_for_.store(0, std::memory_order_relaxed);
            break;
        }
        const bool posted = front_.wait(front_.ctx, config_.timeout_us);
        front_post_pending_.store(false, std::memory_order_seq_cst);
        if (!posted && progress_.load(std::memory_order_acquire) >= target) {
            // Woken by the timeout with the condition already true: a late post, or a lost one if the back's record of
            // a skipped post satisfies this wait. The record is read before the flag is cleared (handshake.h).
            bump(front_timeout_wakes_);
            if (back_skipped_progress_.load(std::memory_order_acquire) >= target) bump(front_lost_wakes_);
        }
        front_waiting_for_.store(0, std::memory_order_relaxed);
        if (progress_.load(std::memory_order_acquire) >= target) break;
    }
    bump(front_wait_ns_, now_ns() - start);
}

uint64_t Handshake::back_wait_for(uint64_t seen, bool may_spin) {
    uint64_t head = head_.load(std::memory_order_acquire);
    if (head > seen || stopped()) return head;
    if (may_spin && config_.spin_us != 0) {
        // The clock is read once every kLoadsPerClockRead loads (vertex_workers.cpp's rule): on the Vita now_ns() is
        // newlib's clock_gettime, a gettimeofday system call of about 8 us, so a read per load made the 50 us spin
        // mostly system calls (the Razor capture of heavy, M18: 4,450 a second, 35 ms a second of the recorder thread).
        constexpr uint32_t kLoadsPerClockRead = 64;
        const uint64_t until = now_ns() + uint64_t(config_.spin_us) * 1000;
        for (uint32_t loads = 1;; ++loads) {
            head = head_.load(std::memory_order_acquire);
            if (head > seen || stopped()) return head;
            if (loads % kLoadsPerClockRead == 0 && now_ns() >= until) break;
        }
    }
    for (;;) {
        // Set the flag, the fence, then re-read: the store must not pass the load (handshake.h).
        back_sleeping_.store(true, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        const uint64_t read_before_sleep = head_.load(std::memory_order_acquire);
        if (read_before_sleep > seen || stopped()) {
            back_sleeping_.store(false, std::memory_order_relaxed);
            return read_before_sleep;
        }
        bump(back_sleeps_);
        const bool posted = back_.wait(back_.ctx, config_.timeout_us);
        back_post_pending_.store(false, std::memory_order_seq_cst);
        if (!posted) {
            head = head_.load(std::memory_order_acquire);
            if (head > seen) {
                bump(back_timeout_wakes_);
                // A packet past the head read before sleeping, published without a post because the flag read clear:
                // the fences failed. (A post the front held, batched wakes, leaves the record as it was.)
                if (front_skipped_head_.load(std::memory_order_acquire) > read_before_sleep) bump(back_lost_wakes_);
            }
        }
        back_sleeping_.store(false, std::memory_order_relaxed);
        head = head_.load(std::memory_order_acquire);
        if (head > seen || stopped()) return head;
    }
}

void Handshake::back_published(uint64_t progress) {
    // Publish, then the fence, then read the front's flag (handshake.h).
    progress_.store(progress, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const uint64_t waiting_for = front_waiting_for_.load(std::memory_order_relaxed);
    if (waiting_for == 0) {
        back_skipped_progress_.store(progress, std::memory_order_release);   // the skipped post's record
    } else if (progress >= waiting_for) {
        // At most one post outstanding: the packets published before the front runs post nothing more (the p21 device
        // run's SEMA_OVF, handshake.h).
        post_front();
    }
}

void Handshake::stop() {
    stop_.store(true, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    back_.post(back_.ctx);
}

Handshake::Counters Handshake::counters() const {
    Counters c;
    c.check_points = check_points_.load(std::memory_order_relaxed);
    c.posts = posts_.load(std::memory_order_relaxed);
    c.held_posts = held_posts_.load(std::memory_order_relaxed);
    c.front_waits = front_waits_.load(std::memory_order_relaxed);
    c.front_wait_ns = front_wait_ns_.load(std::memory_order_relaxed);
    c.back_sleeps = back_sleeps_.load(std::memory_order_relaxed);
    c.timeout_wakes =
        front_timeout_wakes_.load(std::memory_order_relaxed) + back_timeout_wakes_.load(std::memory_order_relaxed);
    c.lost_wakes = front_lost_wakes_.load(std::memory_order_relaxed) + back_lost_wakes_.load(std::memory_order_relaxed);
    return c;
}

}  // namespace xd3d8::detail
