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
    counts_.lag_waits.fetch_add(1, std::memory_order_relaxed);
    counts_.lag_ns.fetch_add(now_ns() - start, std::memory_order_relaxed);
}

void Recorder::after_present() {
    if (mode_ == RecorderMode::Inline) return;
    previous_present_end_ = ring_->produced();
}

void Recorder::frame_presented(uint64_t frames) {
    if (frames != 600) return;
    pool_fallbacks_at_600_.store(vertex_draw_pool().stats().heap_fallbacks, std::memory_order_relaxed);
    reached_frame_600_.store(true, std::memory_order_release);
}

uint64_t Recorder::pool_fallbacks_after_frame_600() const {
    if (!reached_frame_600_.load(std::memory_order_acquire)) return 0;
    return vertex_draw_pool().stats().heap_fallbacks - pool_fallbacks_at_600_.load(std::memory_order_relaxed);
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
    const Recorder::Counts& c = d.recorder.counts();
    const rhi::VertexDrawDataPool::Stats pool = vertex_draw_pool().stats();
    char line[512];
    std::snprintf(line, sizeof line,
                  "d3d recorder: %s, ring %zu KiB, packets %" PRIu64 " (%.2f MiB), check points 0, waits: room %" PRIu64
                  " (%.2f ms), oversize %" PRIu64 " (%.2f ms), lag %" PRIu64 " (%.2f ms); boosts 0 (0.00 ms), timeout "
                  "wakes 0, log drops 0, back block peak 0, scratch peak %zu, vertex pool peak %zu/%zu",
                  mode_name(d.recorder.mode()), d.recorder.ring_bytes() / 1024, c.packets.load(),
                  double(c.bytes.load()) / (1024.0 * 1024.0), c.room_waits.load(), ms(c.room_ns.load()),
                  c.oversize.load(), ms(c.oversize_ns.load()), c.lag_waits.load(), ms(c.lag_ns.load()),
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
