#include "recorder.h"

#include <rhi/vertex_draw_pool.h>
#include <xd3d8_back/vertex_program.h>
#include <xkrnl/log.h>
#include <xplat/xplat.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>

#include "device.h"

namespace xd3d8::detail {

void Recorder::set_mode(RecorderMode mode, size_t ring_bytes) {
    drain();
    mode_ = mode;
    ring_.reset();
    if (mode != RecorderMode::Inline) ring_ = std::make_unique<PacketRing>(ring_bytes);
    previous_present_end_ = 0;
}

uint64_t Recorder::now_ns() {
    return xplat_monotonic_ns();
}

void Recorder::staging_failed() {
    std::fprintf(stderr, "xd3d8: a packet within half the recorder's ring did not fit the empty ring\n");
    std::abort();
}

bool Recorder::run_one() {
    const PacketHeader* header = ring_->peek();
    if (!header) return false;
    back_.execute(*header);
    ring_->release();
    return true;
}

void Recorder::drain() {
    if (!ring_) return;
    while (run_one()) {}
}

void Recorder::before_present() {
    if (mode_ == RecorderMode::Inline) return;
    // Deferred: frame N-1's packets, through its Present, run now, during Swap N; frame N's stay in the ring until
    // Swap N+1. The back is never more than one frame behind.
    if (ring_->consumed() >= previous_present_end_) return;
    const uint64_t start = now_ns();
    while (ring_->consumed() < previous_present_end_ && run_one()) {}
    ++counts_.lag_waits;
    counts_.lag_ns += now_ns() - start;
}

void Recorder::after_present() {
    if (mode_ == RecorderMode::Inline) return;
    previous_present_end_ = ring_->produced();
}

void Recorder::publish_counts() {
    const uint64_t fields[8] = {counts_.packets,   counts_.bytes,       counts_.room_waits, counts_.room_ns,
                                counts_.oversize, counts_.oversize_ns, counts_.lag_waits,  counts_.lag_ns};
    for (size_t i = 0; i < 8; ++i) published_[i].store(fields[i], std::memory_order_relaxed);
}

Recorder::Counts Recorder::published_counts() const {
    uint64_t f[8];
    for (size_t i = 0; i < 8; ++i) f[i] = published_[i].load(std::memory_order_relaxed);
    Counts c;
    c.packets = f[0];
    c.bytes = f[1];
    c.room_waits = f[2];
    c.room_ns = f[3];
    c.oversize = f[4];
    c.oversize_ns = f[5];
    c.lag_waits = f[6];
    c.lag_ns = f[7];
    return c;
}

namespace {

const char* mode_name(RecorderMode mode) {
    switch (mode) {
        case RecorderMode::Inline: return "inline";
        case RecorderMode::Deferred: return "deferred";
        case RecorderMode::Thread: return "thread";
    }
    return "?";
}

double ms(uint64_t ns) { return double(ns) / 1e6; }

}  // namespace

std::string format_recorder_line(const Device& d) {
    const Recorder::Counts c = d.recorder.published_counts();
    const rhi::VertexDrawDataPool::Stats pool = vertex_draw_pool().stats();
    char line[512];
    std::snprintf(line, sizeof line,
                  "d3d recorder: %s, ring %zu KiB, packets %" PRIu64 " (%.2f MiB), check points 0, waits: room %" PRIu64
                  " (%.2f ms), oversize %" PRIu64 " (%.2f ms), lag %" PRIu64 " (%.2f ms); boosts 0 (0.00 ms), timeout "
                  "wakes 0, log drops 0, back block peak 0, scratch peak %zu, vertex pool peak %zu/%zu",
                  mode_name(d.recorder.mode()), d.recorder.ring_bytes() / 1024, c.packets,
                  double(c.bytes) / (1024.0 * 1024.0), c.room_waits, ms(c.room_ns), c.oversize, ms(c.oversize_ns),
                  c.lag_waits, ms(c.lag_ns),
                  d.back_recorder.scratch_peak(), pool.peak[0], pool.peak[1]);
    return line;
}

std::string format_recorder_faults_line(const Device& d) {
    char line[256];
    // T2's form: the vertex pool's fallbacks are the back's one counted heap allocation; the scratch's growths and the
    // block's misses are counted from plan Task T4.3, and lost wakes once there is a thread to wake (T4.1).
    const uint64_t pool = d.recorder.pool_fallbacks_after_frame_600();
    std::snprintf(line, sizeof line,
                  "d3d recorder faults: lost wakes 0, foreign entries %" PRIu64 ", back heap allocations after frame "
                  "600 %" PRIu64 " (pool %" PRIu64 ", scratch 0, block 0)",
                  foreign_entries(), pool, pool);
    return line;
}

void log_recorder_lines(const Device& d) {
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_recorder_line(d).c_str());
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_recorder_faults_line(d).c_str());
}

void Recorder::create(rhi::TextureId id, const rhi::TextureDesc& desc) {
    TextureCreatePacket p;
    p.id = id;
    p.desc = desc;
    send(p);
}

void Recorder::upload(rhi::TextureId id, uint32_t mip, std::shared_ptr<const std::vector<uint8_t>> pixels) {
    TextureUploadPacket p;
    p.id = id;
    p.mip = mip;
    p.pixels = std::move(pixels);
    send(std::move(p));
}

void Recorder::destroy(rhi::TextureId id) {
    TextureDestroyPacket p;
    p.id = id;
    send(p);
}

}  // namespace xd3d8::detail
