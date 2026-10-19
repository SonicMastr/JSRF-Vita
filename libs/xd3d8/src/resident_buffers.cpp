#include "resident_buffers.h"

#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <cinttypes>
#include <cstdio>

#include "device.h"

namespace xd3d8::detail {

bool ResidentBuffers::may_name(uint32_t data, uint64_t frame) const {
    if (!enabled_) return false;
    const auto found = entries_.find(data);
    if (found == entries_.end() || found->second.last_lock == kNever) return true;
    return frame >= found->second.last_lock + kQuietFrames;
}

void ResidentBuffers::note_named(uint32_t data, const uint8_t* base, const uint8_t* run, uint32_t size, uint64_t frame) {
    Entry& e = entries_[data];
    const uint32_t lo = uint32_t(run - base), hi = lo + size;
    if (e.named_frame != frame) {
        // A new frame names it: any frame before keeps naming it until it is recycled.
        if (e.named_frame != kNever) e.named_earlier = true;
        e.named_frame = frame;
        e.base = base;
        e.lo = lo;
        e.hi = hi;
    } else {
        e.lo = std::min(e.lo, lo);
        e.hi = std::max(e.hi, hi);
    }
    ++counts.runs;
    counts.bytes += size;
}

ResidentBuffers::WritePlan ResidentBuffers::before_write(uint32_t data, uint64_t frame, bool freed) {
    WritePlan plan;
    const auto found = entries_.find(data);
    if (found != entries_.end()) {
        const Entry& e = found->second;
        if (e.named_frame == frame) {
            plan.freeze = true;
            plan.span = e.base + e.lo;
            plan.span_bytes = e.hi - e.lo;
        }
        plan.wait_for_earlier = e.named_earlier || (e.named_frame != kNever && e.named_frame < frame);
    }
    if (freed) {
        // The memory goes back to the arena; a buffer made there later starts with no record.
        if (found != entries_.end()) entries_.erase(found);
        return plan;
    }
    Entry& e = entries_[data];
    e.last_lock = frame;
    e.named_frame = kNever;
    e.named_earlier = false;
    return plan;
}

void ResidentBuffers::publish() {
    const uint64_t fields[5] = {counts.runs, counts.bytes, counts.lock_waits, counts.lock_wait_ns, counts.freezes};
    for (size_t i = 0; i < 5; ++i) published_[i].store(fields[i], std::memory_order_relaxed);
}

ResidentCounts ResidentBuffers::published() const {
    ResidentCounts c;
    c.runs = published_[0].load(std::memory_order_relaxed);
    c.bytes = published_[1].load(std::memory_order_relaxed);
    c.lock_waits = published_[2].load(std::memory_order_relaxed);
    c.lock_wait_ns = published_[3].load(std::memory_order_relaxed);
    c.freezes = published_[4].load(std::memory_order_relaxed);
    return c;
}

std::string format_resident_line(const Device& d) {
    const ResidentCounts c = d.resident_buffers.published();
    char line[192];
    std::snprintf(line, sizeof line,
                  "d3d resident: runs %" PRIu64 " (%.1f MiB), lock waits %" PRIu64 " (%.1f ms), freezes %" PRIu64,
                  c.runs, double(c.bytes) / (1024.0 * 1024.0), c.lock_waits, double(c.lock_wait_ns) / 1e6, c.freezes);
    return line;
}

void prepare_buffer_write(Device& d, uint32_t data, bool freed) {
    ResidentBuffers& buffers = d.resident_buffers;
    const ResidentBuffers::WritePlan plan = buffers.before_write(data, d.frames_presented, freed);
    if (!plan.named()) return;
    if (plan.freeze) {
        // Staged (deferred and thread mode) or run (inline) before this returns, so the copy holds the bytes as the
        // draws earlier in this frame named them.
        FreezePacket freeze;
        freeze.span = plan.span;
        freeze.bytes = View{plan.span, plan.span_bytes};
        d.recorder.send(freeze);
        ++buffers.counts.freezes;
    }
    if (plan.wait_for_earlier) {
        // Every packet sent so far runs (the freeze among them), so every earlier frame has been pushed; then every
        // pushed frame is recycled, which the frame queue does only once the GPU is done with it (M17-D5a).
        const uint64_t start = xplat_monotonic_ns();
        d.recorder.drain();
        wait_for_frames_recycled();
        ++buffers.counts.lock_waits;
        buffers.counts.lock_wait_ns += xplat_monotonic_ns() - start;
    }
    // A renderer that keeps what it learnt from resident bytes starts again (the gxm bounds scans).
    rhi::note_resident_write();
}

}  // namespace xd3d8::detail
