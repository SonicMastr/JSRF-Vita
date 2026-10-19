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

void Handshake::front_check_point(uint64_t head) {
    check_points_.store(check_points_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    // Publish, then the fence, then read the sleeper's flag: the store must not pass the load (handshake.h).
    head_.store(head, std::memory_order_release);
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const bool sleeping = !planted_flag_clear_ && back_sleeping_.load(std::memory_order_relaxed);
    if (sleeping) {
        back_.post(back_.ctx);
    } else {
        // The skipped post's record, which a back woken by its timeout checks (handshake.h).
        front_skipped_head_.store(head, std::memory_order_release);
    }
}

void Handshake::front_wait_until(uint64_t target) {
    if (progress_.load(std::memory_order_acquire) >= target) return;
    const uint64_t start = now_ns();
    front_waits_.store(front_waits_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
    // The back may be asleep between check points: wake it unconditionally, never spin (spec M18-D4.6).
    back_.post(back_.ctx);
    for (;;) {
        front_waiting_for_.store(target, std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_seq_cst);
        if (progress_.load(std::memory_order_acquire) >= target) {
            front_waiting_for_.store(0, std::memory_order_relaxed);
            break;
        }
        const bool posted = front_.wait(front_.ctx, config_.timeout_us);
        if (!posted && progress_.load(std::memory_order_acquire) >= target) {
            // Woken by the timeout with the condition already true: a late post, or a lost one if the back's record of
            // a skipped post satisfies this wait. The record is read before the flag is cleared (handshake.h).
            front_timeout_wakes_.store(front_timeout_wakes_.load(std::memory_order_relaxed) + 1,
                                       std::memory_order_relaxed);
            if (back_skipped_progress_.load(std::memory_order_acquire) >= target)
                front_lost_wakes_.store(front_lost_wakes_.load(std::memory_order_relaxed) + 1,
                                        std::memory_order_relaxed);
        }
        front_waiting_for_.store(0, std::memory_order_relaxed);
        if (progress_.load(std::memory_order_acquire) >= target) break;
    }
    front_wait_ns_.store(front_wait_ns_.load(std::memory_order_relaxed) + (now_ns() - start),
                         std::memory_order_relaxed);
}

uint64_t Handshake::back_wait_for(uint64_t seen, bool may_spin) {
    uint64_t head = head_.load(std::memory_order_acquire);
    if (head > seen || stopped()) return head;
    if (may_spin && config_.spin_us != 0) {
        const uint64_t until = now_ns() + uint64_t(config_.spin_us) * 1000;
        do {
            head = head_.load(std::memory_order_acquire);
            if (head > seen || stopped()) return head;
        } while (now_ns() < until);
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
        back_sleeps_.store(back_sleeps_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        const bool posted = back_.wait(back_.ctx, config_.timeout_us);
        if (!posted) {
            head = head_.load(std::memory_order_acquire);
            if (head > seen) {
                back_timeout_wakes_.store(back_timeout_wakes_.load(std::memory_order_relaxed) + 1,
                                          std::memory_order_relaxed);
                // A packet past the head read before sleeping, published without a post: the fences failed.
                if (front_skipped_head_.load(std::memory_order_acquire) > read_before_sleep)
                    back_lost_wakes_.store(back_lost_wakes_.load(std::memory_order_relaxed) + 1,
                                           std::memory_order_relaxed);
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
        front_.post(front_.ctx);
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
    c.front_waits = front_waits_.load(std::memory_order_relaxed);
    c.front_wait_ns = front_wait_ns_.load(std::memory_order_relaxed);
    c.back_sleeps = back_sleeps_.load(std::memory_order_relaxed);
    c.timeout_wakes =
        front_timeout_wakes_.load(std::memory_order_relaxed) + back_timeout_wakes_.load(std::memory_order_relaxed);
    c.lost_wakes = front_lost_wakes_.load(std::memory_order_relaxed) + back_lost_wakes_.load(std::memory_order_relaxed);
    return c;
}

}  // namespace xd3d8::detail
