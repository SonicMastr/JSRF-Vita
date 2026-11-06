#pragma once
// Resident vertex buffers (spec M18-D4.11): which stream-0 vertex buffers a draw may name where they lie in guest
// memory instead of copying, and what the front must do before the game writes one that recordings name.
//
// A buffer is named in place while it has gone two whole frames without a Lock (the game rewrites some buffers every
// frame; those stay copied), and only a buffer D3D created: its memory is freed only through destroy_resource, which
// calls before_write, while a header the game built keeps memory the game frees without telling xd3d8. Before a write
// (D3DVertexBuffer_Lock, or destroy_resource freeing the memory) of a buffer recordings name:
//   - draws earlier in this frame named it: the front copies the span they named into a freeze packet before the Lock
//     returns, and the back repoints those draws to the copy;
//   - a frame before this one named it: the front drains the recorder and waits until the frame queue has recycled
//     every pushed frame, so the GPU has finished reading it (the Xbox's own rule: a Lock waits for the GPU).
#include <atomic>
#include <cstdint>
#include <string>
#include <map>
#include "address_map.h"

namespace xd3d8::detail {

struct Device;

// The `d3d resident:` line's counts (spec M18-D4.11), the front's thread only.
struct ResidentCounts {
    uint64_t runs = 0;           // draws whose vertex run was named in place
    uint64_t bytes = 0;          // and their bytes
    uint64_t lock_waits = 0;     // writes that waited for the frames naming the buffer to be recycled
    uint64_t lock_wait_ns = 0;
    uint64_t lock_skips = 0;     // writes whose earlier frames had all been recycled already: no wait
    uint64_t freezes = 0;        // writes that froze this frame's runs (a freeze packet)
};

class ResidentBuffers {
public:
    static constexpr uint64_t kNever = UINT64_MAX;
    // How many frames a buffer must go without a Lock before draws name it in place.
    static constexpr uint64_t kQuietFrames = 2;

    void set_enabled(bool enabled) { enabled_ = enabled; }
    bool enabled() const { return enabled_; }

    // Whether a draw in front frame `frame` may name the run of the vertex buffer whose memory starts at guest `data`
    // in place. False when disabled.
    bool may_name(uint32_t data, uint64_t frame);
    // A draw in frame `frame` named [run, run + size) of the buffer at guest `data`, whose memory starts at host `base`.
    void note_named(uint32_t data, const uint8_t* base, const uint8_t* run, uint32_t size, uint64_t frame);
    // The bytes a draw may read from the buffer at guest `data`: `query(data)` the first time (MmQueryAllocationSize),
    // then kept with the buffer's record. A buffer D3D created keeps its one allocation until destroy_resource frees it,
    // which drops the record (before_write with `freed`), so the kept size is never a freed block's. When disabled it
    // asks every time, as before.
    template <typename Query>
    uint32_t readable(uint32_t data, Query&& query) {
        if (!enabled_) return query(data);
        Entry& e = entry(data);
        if (!e.readable_known) {
            e.readable = query(data);
            e.readable_known = true;
        }
        return e.readable;
    }

    // What a write of the buffer at guest `data` in frame `frame` needs, and the buffer's record of it: the write counts
    // as a Lock (the buffer is copied until it is quiet again), or, with `freed`, the record is dropped.
    struct WritePlan {
        bool freeze = false;           // draws earlier in this frame named [span, span + span_bytes)
        const uint8_t* span = nullptr;
        uint32_t span_bytes = 0;
        // The latest front frame before this one that named it (kNever: none): it and every frame before it must have
        // been recycled before the write.
        uint64_t earlier_frame = kNever;
        bool named() const { return freeze || earlier_frame != kNever; }
    };
    // A `data` that is not a buffer's start but lies inside a named one (a header over part of it) is that buffer's
    // write. Disabled, nothing is planned or recorded.
    WritePlan before_write(uint32_t data, uint64_t frame, bool freed);
    // The buffers with a record (tests).
    size_t record_count() const { return entries_.size(); }

    ResidentCounts counts;
    // Writes that freed a buffer's memory (prepare_buffer_write with `freed`), enabled or not: a Lock's fast path holds
    // only while none happened since the game thread's last look (spec M26, front_log.h vertex_lock_without_drain).
    uint64_t frees = 0;
    // Copies `counts` where other threads read them (published): at every Swap. The front's thread only.
    void publish();
    // The counts as of the last publish. Any thread; each field is its own relaxed atomic.
    ResidentCounts published() const;

private:
    struct Entry {
        uint64_t last_lock = kNever;     // the frame of the last write; kNever: none seen
        uint64_t named_frame = kNever;   // the last frame whose draws named it in place
        uint64_t earlier_frame = kNever; // the last frame before named_frame that named it
        const uint8_t* base = nullptr;   // the buffer's memory, host address
        uint32_t lo = 0, hi = 0;         // named_frame's runs, as offsets from base: [lo, hi)
        uint32_t readable = 0;           // readable()'s kept answer
        bool readable_known = false;
        uint32_t span = 0;               // what named_spans_ holds for this buffer (0: no row yet)
    };
    // The record of `data`, made if needed. The last one found is kept: a run of draws uses one buffer, and the map's
    // search at every draw was 3% of heavy's game thread on the PC. Map values stay put, so the pointer is valid until
    // its record is erased (before_write with `freed`, which forgets it).
    Entry& entry(uint32_t data) {
        if (last_entry_ && last_data_ == data) return *last_entry_;
        last_data_ = data;
        last_entry_ = &entries_[data];
        return *last_entry_;
    }
    AddressMap<uint32_t, Entry> entries_;   // per draw: no division per lookup (address_map.h)
    // The buffers draws have named, by start, with their readable bytes: before_write finds the one a write lands in.
    std::map<uint32_t, uint32_t> named_spans_;
    uint32_t last_data_ = 0;
    Entry* last_entry_ = nullptr;
    bool enabled_ = false;
    std::atomic<uint64_t> published_[6] = {};
};

// `d3d resident: runs <n> (<MiB> MiB), lock waits <n> (<ms> ms), skipped <n>, freezes <n>`, from the published counts (spec
// M18-D4.11), with the recorder's lines at every census window's edge.
std::string format_resident_line(const Device& d);
// The frame queue's wait until every pushed frame is recycled (rhi::FrameQueue::wait_until_drained); nothing without a
// queue (tests). present.cpp, which holds the queue.
void wait_for_frames_recycled();
// Whether every recording holding a frame numbered `frame_number` or lower has been recycled
// (rhi::FrameQueue::recycled_through); true without a queue.
bool frames_recycled_through(uint64_t frame_number);
// Whether draws may name vertex buffers in place (xd3d8::set_resident_vertices), read when the device is made.
bool resident_vertices_enabled();

// Runs before_write's plan on the device: the freeze packet, the drain and the frame queue's wait, and tells rhi that
// resident bytes are about to change (rhi::note_resident_write). The front's thread only.
// True when the write had a plan (a freeze, or an earlier frame that named the buffer): a Lock through the front log's fast
// path must never have one (spec M26).
bool prepare_buffer_write(Device& d, uint32_t data, bool freed);

}  // namespace xd3d8::detail
