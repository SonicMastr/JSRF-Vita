#include "resident_buffers.h"

#include <rhi/rhi.h>
#include <xplat/xplat.h>

#include <algorithm>
#include <iterator>
#include <cinttypes>
#include <cstdio>

#include "device.h"

namespace xd3d8::detail {

bool ResidentBuffers::may_name(uint32_t data, uint64_t frame) {
    if (!enabled_) return false;
    const Entry& e = entry(data);
    return e.last_lock == kNever || frame >= e.last_lock + kQuietFrames;
}

void ResidentBuffers::note_named(uint32_t data, const uint8_t* base, const uint8_t* run, uint32_t size, uint64_t frame) {
    Entry& e = entry(data);
    // The span a write through another header can land in (before_write): the bytes draws may read, at least this run.
    // The map row changes only when the span grows: its search at every draw cost the game thread a tree walk.
    const uint32_t span = std::max<uint32_t>(e.readable_known ? e.readable : 0, uint32_t(run - base) + size);
    if (span > e.span) {
        named_spans_[data] = span;
        e.span = span;
    }
    const uint32_t lo = uint32_t(run - base), hi = lo + size;
    if (e.named_frame != frame) {
        // A new frame names it: the frame before keeps naming it until it is recycled.
        if (e.named_frame != kNever) e.earlier_frame = e.named_frame;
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
    if (!enabled_) return plan;   // nothing is named in place, so nothing needs a plan or a record
    // A header over part of a named buffer writes that buffer: the named span holding `data`, if not its start.
    if (!entries_.contains(data)) {
        const auto after = named_spans_.upper_bound(data);
        if (after != named_spans_.begin()) {
            const auto span = std::prev(after);
            if (data - span->first < span->second) data = span->first;
        }
    }
    const Entry* found = entries_.find(data);
    if (found) {
        const Entry& e = *found;
        if (e.named_frame == frame) {
            plan.freeze = true;
            plan.span = e.base + e.lo;
            plan.span_bytes = e.hi - e.lo;
        }
        plan.earlier_frame = e.named_frame != kNever && e.named_frame < frame ? e.named_frame : e.earlier_frame;
    }
    if (freed) {
        // The memory goes back to the arena; a buffer made there later starts with no record.
        if (found) {
            if (last_entry_ == found) last_entry_ = nullptr;
            entries_.erase(data);
        }
        named_spans_.erase(data);
        return plan;
    }
    Entry& e = entry(data);
    e.last_lock = frame;
    e.named_frame = kNever;
    e.earlier_frame = kNever;
    return plan;
}

void ResidentBuffers::publish() {
    const uint64_t fields[6] = {counts.runs,         counts.bytes,   counts.lock_waits,
                                counts.lock_wait_ns, counts.freezes, counts.lock_skips};
    for (size_t i = 0; i < 6; ++i) published_[i].store(fields[i], std::memory_order_relaxed);
}

ResidentCounts ResidentBuffers::published() const {
    ResidentCounts c;
    c.runs = published_[0].load(std::memory_order_relaxed);
    c.bytes = published_[1].load(std::memory_order_relaxed);
    c.lock_waits = published_[2].load(std::memory_order_relaxed);
    c.lock_wait_ns = published_[3].load(std::memory_order_relaxed);
    c.freezes = published_[4].load(std::memory_order_relaxed);
    c.lock_skips = published_[5].load(std::memory_order_relaxed);
    return c;
}

std::string format_resident_line(const Device& d) {
    const ResidentCounts c = d.resident_buffers.published();
    char line[192];
    std::snprintf(line, sizeof line,
                  "d3d resident: runs %" PRIu64 " (%.1f MiB), lock waits %" PRIu64 " (%.1f ms), skipped %" PRIu64
                  ", freezes %" PRIu64,
                  c.runs, double(c.bytes) / (1024.0 * 1024.0), c.lock_waits, double(c.lock_wait_ns) / 1e6, c.lock_skips,
                  c.freezes);
    return line;
}

bool prepare_buffer_write(Device& d, uint32_t data, bool freed) {
    ResidentBuffers& buffers = d.resident_buffers;
    if (freed) ++buffers.frees;
    const ResidentBuffers::WritePlan plan = buffers.before_write(data, d.frames_presented, freed);
    if (!plan.named()) return false;
    if (plan.freeze) {
        // Staged (deferred and thread mode) or run (inline) before this returns, so the copy holds the bytes as the
        // draws earlier in this frame named them.
        FreezePacket freeze;
        freeze.span = plan.span;
        freeze.bytes = View{plan.span, plan.span_bytes};
        d.recorder.send(freeze);
        ++buffers.counts.freezes;
    }
    if (plan.earlier_frame != ResidentBuffers::kNever) {
        // Front frame f records into recording f + 1 (frame_builder.cpp). While the front is in frame F every recording
        // up to F - 1 has been pushed (Swap F waited for Present F - 1, spec M18-D4.3; inline and deferred are no later),
        // so when the earlier frame is F - 2 or older and the queue has recycled every recording up to its number, the
        // GPU has finished it and everything before it: no wait.
        const uint64_t frame = d.frames_presented;
        if (plan.earlier_frame + 2 <= frame && frames_recycled_through(plan.earlier_frame + 1)) {
            ++buffers.counts.lock_skips;
            rhi::note_resident_write();
            return true;
        }
        // Otherwise every packet sent so far runs (the freeze among them), so every earlier frame has been pushed; then
        // every pushed frame is recycled, which the frame queue does only once the GPU is done with it (M17-D5a).
        const uint64_t start = xplat_monotonic_ns();
        d.recorder.drain();
        wait_for_frames_recycled();
        ++buffers.counts.lock_waits;
        buffers.counts.lock_wait_ns += xplat_monotonic_ns() - start;
    }
    // A renderer that keeps what it learnt from resident bytes starts again (the gxm bounds scans).
    rhi::note_resident_write();
    return true;
}

}  // namespace xd3d8::detail
