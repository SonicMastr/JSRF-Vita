#include <xplat/xplat.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <utility>

#include "rhi/arena_stats.h"
#include "rhi/rhi.h"

namespace rhi {

FrameList FrameQueue::acquire_frame() {
    FrameList frame;
    bool fresh = true;
    ArenaBlock block;   // the block a fresh recording is bound to, if one is left to lend
    xplat_mutex_lock(lock_);
    if (wait_for_recycled_ && !reusable_ready_ && spares_.empty() && fresh_recordings_left_ == 0) {
        // Both accountings time this one wait: storage_waits (spec M17-D5a, the end-of-run line) in all, and the
        // census (spec M18-D1) by whoever holds the oldest outstanding recording, from now until it changes
        // (account_wait_locked at every queue event) or the wait ends.
        const uint64_t wait_start = xplat_monotonic_ns();
        ++wait_stats_.acquire_waits;
        producer_waiting_ = true;
        holder_since_ns_ = wait_start;
        holder_ = holder_locked();
        while (wait_for_recycled_ && !reusable_ready_ && spares_.empty() && fresh_recordings_left_ == 0)
            xplat_cond_wait(recycled_, lock_);
        account_wait_locked();
        producer_waiting_ = false;
        ++storage_waits_.count;
        storage_waits_.ns += xplat_monotonic_ns() - wait_start;
    }
    if (!spares_.empty()) {
        frame = std::move(spares_.back());
        spares_.pop_back();
        fresh = false;
    } else if (reusable_ready_) {
        std::swap(frame, reusable_);
        reusable_ready_ = false;
        fresh = false;
    } else if (wait_for_recycled_) {
        --fresh_recordings_left_;
        // Spec M17-D5a: the next block not yet lent, chosen under the lock so that no block is lent twice.
        if (blocks_lent_ < reservation_.blocks.size()) block = reservation_.blocks[blocks_lent_++];
    }
    xplat_mutex_unlock(lock_);
    // A fresh recording is given its whole storage now, outside the lock: its block, or its reserved heap arena. It is
    // then the same size as every other recording and never needs to allocate again (FrameReservation). A bound
    // recording's reserve() reserves only the draw records.
    if (fresh && block.data) frame.bind_block(block);
    if (fresh && reserved()) frame.reserve(reservation_.arena_bytes, reservation_.draws);
    return frame;
}

void FrameQueue::recycle_locked(FrameList&& frame) {
    if (wait_for_recycled_ && reserved()) {
        // Fixed recordings are the only storage there is: keep each one that comes back, so that no recording is ever
        // freed and replaced by a fresh allocation (an 8 MiB block freed between the game's own allocations may be
        // gone by the time the replacement is asked for), and no lent block is ever dropped with its recording. The
        // owners stay as many as the fresh budget allowed.
        spares_.push_back(std::move(frame));
        xplat_cond_signal(recycled_);
        return;
    }
    // Only one spare arena is retained. When two owners finish before an
    // acquire, discarding either arena must return its recording allowance;
    // otherwise the bounded pipeline gradually collapses to a single owner
    // (M16 CPU86 queue-wait trace and the completed-burst regression test).
    if (wait_for_recycled_ && reusable_ready_) ++fresh_recordings_left_;
    if (!reusable_ready_ || frame.arena().capacity() >= reusable_.arena().capacity())
        reusable_ = std::move(frame);
    reusable_ready_ = true;
    if (recycled_) xplat_cond_signal(recycled_);
}

void FrameQueue::recycle_frame(FrameList&& frame) {
    const uint64_t oldest = frame.oldest_frame();
    frame.reset();
    xplat_mutex_lock(lock_);
    // A recording the producer recycles itself (tests) was never pushed, and is not in outstanding_.
    if (const auto found = outstanding_.find(oldest); found != outstanding_.end()) outstanding_.erase(found);
    account_wait_locked();
    // The consumer gives back the recording it executed, or (with D5a's parking) one it parked earlier. A recording the
    // producer recycles itself (tests) was never popped, and changes neither count.
    if (consumer_executing_ > 0) --consumer_executing_;
    else if (consumer_parked_ > 0) --consumer_parked_;
    recycle_locked(std::move(frame));
    account_wait_locked();
    xplat_mutex_unlock(lock_);
}

void FrameQueue::wait_until_drained() {
    for (;;) {
        xplat_mutex_lock(lock_);
        const bool drained = frames_.empty() && consumer_executing_ == 0 && consumer_parked_ == 0;
        xplat_mutex_unlock(lock_);
        if (drained) return;
        xplat_sleep_ns(200'000);
    }
}

bool FrameQueue::recycled_through(uint64_t frame_number) const {
    xplat_mutex_lock(lock_);
    const bool done = outstanding_.empty() || *outstanding_.begin() > frame_number;
    xplat_mutex_unlock(lock_);
    return done;
}

void FrameQueue::note_parked() {
    xplat_mutex_lock(lock_);
    account_wait_locked();
    if (consumer_executing_ > 0) {
        --consumer_executing_;
        ++consumer_parked_;
    }
    account_wait_locked();
    xplat_mutex_unlock(lock_);
}

FrameQueue::Holder FrameQueue::holder_locked() const {
    // The oldest outstanding recording: a parked one was executed before the one executing now, and a queued one has
    // not been executed yet.
    if (consumer_parked_ > 0) return Holder::GpuFence;
    if (consumer_executing_ > 0) return Holder::Executing;
    if (!frames_.empty()) return Holder::Queued;
    return Holder::Other;   // the consumer holds nothing and nothing is queued: a hand-off in progress
}

void FrameQueue::account_wait_locked() {
    if (!producer_waiting_) return;
    const uint64_t now = xplat_monotonic_ns();
    wait_stats_.acquire_ns[size_t(holder_)] += now - holder_since_ns_;
    holder_since_ns_ = now;
    holder_ = holder_locked();
}

uint64_t FrameQueue::WaitStats::acquire_total_ns() const {
    uint64_t total = 0;
    for (const uint64_t ns : acquire_ns) total += ns;
    return total;
}

FrameQueue::WaitStats FrameQueue::wait_stats() const {
    xplat_mutex_lock(lock_);
    WaitStats stats = wait_stats_;
    // A wait in progress counts up to now, so a census sample taken while the game waits is not short of it.
    if (producer_waiting_) stats.acquire_ns[size_t(holder_)] += xplat_monotonic_ns() - holder_since_ns_;
    xplat_mutex_unlock(lock_);
    return stats;
}

FrameQueue::FrameQueue(size_t capacity, size_t fresh_recordings, FrameReservation reservation)
    : capacity_(capacity == 0 ? 1 : capacity), reservation_(std::move(reservation)), fresh_recordings_left_(fresh_recordings),
      wait_for_recycled_(fresh_recordings != 0), lock_(xplat_mutex_create()), arrived_(xplat_cond_create()),
      recycled_(wait_for_recycled_ ? xplat_cond_create() : nullptr) {
    // Blocks are lent for good: without a fresh-recording budget the queue would discard returned recordings, and the
    // block of a discarded one would be lost (spec M17-D5a).
    if (!reservation_.blocks.empty() && fresh_recordings == 0) {
        if (arrived_) xplat_cond_destroy(arrived_);   // recycled_ is null: there is no budget
        if (lock_) xplat_mutex_destroy(lock_);
        throw std::invalid_argument("rhi::FrameQueue: arena blocks need a fresh-recording budget");
    }
    // Nothing can hand frames over without them; stop loudly, like xkrnl's ExitSignal does.
    if (!lock_ || !arrived_ || (wait_for_recycled_ && !recycled_)) {
        std::fprintf(stderr, "rhi: cannot create the frame queue's mutex or condition variable\n");
        std::abort();
    }
}

FrameQueue::~FrameQueue() {
    if (recycled_) xplat_cond_destroy(recycled_);
    xplat_cond_destroy(arrived_);
    xplat_mutex_destroy(lock_);
}

void FrameQueue::keep(std::vector<uint64_t> frame_numbers) {
    std::sort(frame_numbers.begin(), frame_numbers.end());
    xplat_mutex_lock(lock_);
    kept_ = std::move(frame_numbers);
    xplat_mutex_unlock(lock_);
}

void FrameQueue::preserve_all() {
    // Startup-only: no recording has escaped the queue yet. The bounded
    // ownership budget includes one frame being recorded or executed.
    if (!recycled_) recycled_ = xplat_cond_create();
    if (!recycled_) {
        std::fprintf(stderr, "rhi: cannot create census recycling condition variable\n");
        std::abort();
    }
    preserve_all_ = true;
    wait_for_recycled_ = true;
    fresh_recordings_left_ = capacity_ + 1;
}

void FrameQueue::keep_every_frame() {
    // Without a budget the producer has never waited: give it preserve_all()'s capacity + 1 recordings. With one, the
    // producer already waits for recycled storage, and only the drops have to stop: replacing the budget would hand
    // out more recordings than the host sized (on the Vita, more than it has arena blocks for).
    if (!wait_for_recycled_) {
        preserve_all();
        return;
    }
    preserve_all_ = true;
}

size_t FrameQueue::push(FrameList&& frame) {
    detail::note_frame_pushed(frame.arena().size(), frame.draws().size(), frame.draws().capacity() * sizeof(DrawCall));
    if (frame.outgrew_block() ||
        (reservation_.arena_bytes != 0 &&
         (frame.arena().size() > reservation_.arena_bytes || frame.draws().size() > reservation_.draws)))
        detail::note_frame_over_reservation();
    xplat_mutex_lock(lock_);
    const bool was_empty = frames_.empty();
    size_t dropped_now = 0;
    // The oldest pending frame that keep() did not list, if the queue is full and there is one.
    auto victim = frames_.end();
    if (!preserve_all_ && frames_.size() >= capacity_) {
        victim = std::find_if(frames_.begin(), frames_.end(), [this](const FrameList& f) {
            return !std::binary_search(kept_.begin(), kept_.end(), f.frame_number());
        });
    }
    if (victim != frames_.end()) {
        // The victim is not drawn, but its texture commands must still reach the backend (plan ruling R4): they move
        // to the front of the frame that runs after it, which is the pushed one when the victim was the newest.
        FrameList dropped = std::move(*victim);
        const auto after = frames_.erase(victim);
        FrameList& next = after == frames_.end() ? frame : *after;
        // Spec M18-D4.11: the victim leaves the outstanding set, and a queued receiver may now hold an older frame.
        if (const auto found = outstanding_.find(dropped.oldest_frame()); found != outstanding_.end())
            outstanding_.erase(found);
        if (after != frames_.end()) {
            if (const auto found = outstanding_.find(next.oldest_frame()); found != outstanding_.end())
                outstanding_.erase(found);
        }
        // With a reservation the receiving frame takes only what its storage already holds, so absorbing never
        // regrows it; without one, as many frames as are dropped in a row pile up in it.
        AbsorbLimits limits;
        if (reserved()) {
            limits.arena_bytes = next.arena().capacity();
            limits.draws = next.draws().capacity();
        }
        next.absorb_resources(std::move(dropped), limits);
        if (after != frames_.end()) outstanding_.insert(next.oldest_frame());
        // Its resources now belong to next. Reuse the obsolete draw storage instead of fragmenting the host heap.
        dropped.reset();
        recycle_locked(std::move(dropped));
        ++dropped_;
        dropped_now = 1;
    }
    // Only a queue that was empty before this push starts a new stretch of queued time: a drop replaces a queued frame
    // with this one, and the queue was never empty in between.
    if (was_empty) nonempty_since_ns_ = xplat_monotonic_ns();
    outstanding_.insert(frame.oldest_frame());
    frames_.push_back(std::move(frame));
    xplat_cond_signal(arrived_);
    xplat_mutex_unlock(lock_);
    return dropped_now;
}

bool FrameQueue::pop_wait(FrameList& out, uint64_t timeout_ns) {
    xplat_mutex_lock(lock_);
    if (frames_.empty() && timeout_ns > 0) {
        // One timed wait, then re-check: a spurious wake-up only shortens the wait, which the render loop tolerates
        // (it calls pop_wait again). The census counts it: the render thread waiting for the game (spec M18-D1).
        const uint64_t wait_start = xplat_monotonic_ns();
        xplat_cond_wait_timeout_ns(arrived_, lock_, timeout_ns);
        ++wait_stats_.pop_waits;
        wait_stats_.pop_wait_ns += xplat_monotonic_ns() - wait_start;
    }
    const bool got = !frames_.empty();
    if (got) {
        // The producer cannot be waiting in acquire_frame while it pushes (one producer), so only a pop, a recycle or
        // note_parked can move the holder of its wait.
        account_wait_locked();
        out = std::move(frames_.front());
        frames_.pop_front();
        if (frames_.empty()) nonempty_since_ns_ = 0;
        ++consumer_executing_;
        account_wait_locked();
    }
    xplat_mutex_unlock(lock_);
    return got;
}

FrameQueue::StorageWaits FrameQueue::storage_waits() const {
    xplat_mutex_lock(lock_);
    const StorageWaits waits = storage_waits_;
    xplat_mutex_unlock(lock_);
    return waits;
}

uint64_t FrameQueue::queued_for_ns() const {
    xplat_mutex_lock(lock_);
    const uint64_t since = frames_.empty() ? 0 : nonempty_since_ns_;
    xplat_mutex_unlock(lock_);
    if (since == 0) return 0;
    const uint64_t now = xplat_monotonic_ns();
    return now > since ? now - since : 1;   // a frame queued at this very instant still counts as queued
}

uint64_t FrameQueue::dropped() const {
    xplat_mutex_lock(lock_);
    const uint64_t n = dropped_;
    xplat_mutex_unlock(lock_);
    return n;
}

}  // namespace rhi
