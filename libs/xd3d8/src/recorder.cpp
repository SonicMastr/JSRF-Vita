#include "recorder.h"

#include <rhi/vertex_draw_pool.h>
#include <xd3d8_back/vertex_program.h>
#include <xkrnl/log.h>
#include <xplat/xplat.h>

#include <cinttypes>
#include <cstdio>
#include <cstdlib>

#include "change_census.h"
#include "device.h"
#include "kernel_log.h"

namespace xd3d8::detail {

void Recorder::note_census(PacketType type, size_t bytes) {
    change_census().on_packet(type, bytes);
}

namespace {

void append(std::vector<uint8_t>& out, const void* bytes, size_t size) {
    const auto* p = static_cast<const uint8_t*>(bytes);
    out.insert(out.end(), p, p + size);
}

}  // namespace

void Recorder::send_transform(uint32_t state, const D3DMATRIX& matrix) {
    if (mode_ == RecorderMode::Inline) {
        TransformPacket packet;
        packet.state = state;
        packet.matrix = matrix;
        send(packet);
        return;
    }
    const uint32_t kind = kStateRecordTransform;
    append(batch_, &kind, 4);
    append(batch_, &state, 4);
    append(batch_, &matrix, sizeof matrix);
    if (batch_.size() >= kBatchBytes) flush_batch();
}

void Recorder::send_vertex_constants(uint32_t first, const uint8_t* rows, uint32_t count) {
    if (mode_ == RecorderMode::Inline) {
        VertexConstantsPacket packet;
        packet.first = first;
        packet.count = count;
        packet.rows = View{rows, count * 16};
        send(packet);
        return;
    }
    const uint32_t kind = kStateRecordVertexConstants;
    append(batch_, &kind, 4);
    append(batch_, &first, 4);
    append(batch_, &count, 4);
    append(batch_, rows, size_t(count) * 16);
    if (batch_.size() >= kBatchBytes) flush_batch();
}

void Recorder::flush_batch() {
    if (batch_.empty()) return;
    StateBatchPacket packet;
    packet.records = View{batch_.data(), uint32_t(batch_.size())};
    send_now(packet);   // staging copies the records, so the batch's storage is free again at once
    batch_.clear();
}

Recorder::~Recorder() {
    // The thread runs what was published; the device's teardown (destroy_device) has drained already.
    if (thread_) {
        thread_->channel().wait_until_empty();
        thread_.reset();
    }
}

void Recorder::set_mode(RecorderMode mode, size_t ring_bytes, const RecorderThreadConfig& thread_config) {
    drain();
    if (thread_) {
        thread_.reset();
        back_.set_log(kernel_log());
        back_.set_messages(nullptr);
    }
    mode_ = mode;
    ring_.reset();
    if (mode == RecorderMode::Deferred) ring_ = std::make_unique<PacketRing>(ring_bytes);
    if (mode == RecorderMode::Thread) thread_ = std::make_unique<RecorderThread>(back_, ring_bytes, thread_config);
    previous_present_end_ = 0;
    since_check_point_ = 0;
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

// Spec M18-D4.6: while the front waits on the recorder, the recorder runs boosted, so no common-queue thread keeps the
// game thread waiting behind a thread at 191.
void Recorder::wait_for_room(size_t bytes) {
    thread_->boost().raise();
    thread_->channel().wait_for_room(bytes);
    thread_->boost().lower();
    deliver_messages();
}

void Recorder::wait_until_empty() {
    thread_->boost().raise();
    thread_->channel().wait_until_empty();
    thread_->boost().lower();
    deliver_messages();
}

void Recorder::wait_until_released(uint64_t position) {
    thread_->boost().raise();
    thread_->channel().wait_until_released(position);
    thread_->boost().lower();
    deliver_messages();
}

void Recorder::drain() {
    flush_batch();   // spec M24-D3: what drain waits for includes the pending setter calls
    if (thread_) {
        wait_until_empty();
        return;
    }
    if (!ring_) return;
    while (run_one()) {}
}

void Recorder::deliver_messages() {
    if (!thread_) return;
    // On the front's thread: the kernel's warned set still removes duplicates, and its lock and the log's mutex are
    // taken here, never by the recorder (spec M18-D4.1 "Logging"). Retired shaders are freed by drain itself.
    thread_->messages().drain([](const BackMessages::Message& m) {
        if (m.kind == BackMessages::Message::Kind::Warn) xkrnl::warn_once(m.function, m.value, m.text);
        else if (m.kind == BackMessages::Message::Kind::Info) xkrnl::log(xkrnl::LogLevel::Info, "%s", m.text);
    });
}

void Recorder::before_present() {
    if (mode_ == RecorderMode::Inline) return;
    if (mode_ == RecorderMode::Thread) {
        // Frame N-1's packets, through its Present, have run by the end of this wait: the recorder is never more than
        // one frame behind, and this is the only wait a Swap has (spec M18-D4.3).
        deliver_messages();
        if (thread_->channel().handshake().progress() >= previous_present_end_) return;
        const uint64_t start = now_ns();
        wait_until_released(previous_present_end_);
        ++counts_.lag_waits;
        counts_.lag_ns += now_ns() - start;
        return;
    }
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
    // Thread: the byte position right after Present N, which is a check point, so it is published already.
    previous_present_end_ = thread_ ? thread_->channel().ring().write_position() : ring_->produced();
}

Handshake::Counters Recorder::handshake_counts() const {
    return thread_ ? thread_->channel().handshake().counters() : Handshake::Counters{};
}

uint64_t Recorder::boosts() const {
    return thread_ ? thread_->boost().boosts() : 0;
}

uint64_t Recorder::boosted_ns() const {
    return thread_ ? thread_->boost().boosted_ns() : 0;
}

void Recorder::publish_counts() {
    const uint64_t fields[kCountFields] = {counts_.packets,     counts_.bytes,     counts_.room_waits,
                                           counts_.room_ns,     counts_.oversize,  counts_.oversize_ns,
                                           counts_.lag_waits,   counts_.lag_ns,    counts_.oversize_bytes};
    for (size_t i = 0; i < kCountFields; ++i) published_[i].store(fields[i], std::memory_order_relaxed);
}

Recorder::Counts Recorder::published_counts() const {
    uint64_t f[kCountFields];
    for (size_t i = 0; i < kCountFields; ++i) f[i] = published_[i].load(std::memory_order_relaxed);
    Counts c;
    c.packets = f[0];
    c.bytes = f[1];
    c.room_waits = f[2];
    c.room_ns = f[3];
    c.oversize = f[4];
    c.oversize_ns = f[5];
    c.lag_waits = f[6];
    c.lag_ns = f[7];
    c.oversize_bytes = f[8];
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
    const Handshake::Counters h = d.recorder.handshake_counts();
    const rhi::VertexDrawDataPool::Stats pool = vertex_draw_pool().stats();
    char line[512];
    // Every count as uint64_t and PRIu64, none as size_t and %zu: this branch's VitaSDK newlib has no C99 length
    // modifiers (its printf prints "zu" and shifts every later argument; main's 05d208cb wraps newlib's formatters).
    std::snprintf(line, sizeof line,
                  "d3d recorder: %s, ring %" PRIu64 " KiB, packets %" PRIu64 " (%.2f MiB), check points %" PRIu64
                  ", waits: room %" PRIu64 " (%.2f ms), oversize %" PRIu64 " (%.2f ms), lag %" PRIu64
                  " (%.2f ms); boosts %" PRIu64 " (%.2f ms), timeout wakes %" PRIu64 ", log drops %" PRIu64
                  ", back block peak %" PRIu64 ", scratch peak %" PRIu64 ", vertex pool peak %" PRIu64 "/%" PRIu64,
                  mode_name(d.recorder.mode()), uint64_t(d.recorder.ring_bytes() / 1024), c.packets,
                  double(c.bytes) / (1024.0 * 1024.0), h.check_points, c.room_waits, ms(c.room_ns), c.oversize,
                  ms(c.oversize_ns), c.lag_waits, ms(c.lag_ns), d.recorder.boosts(), ms(d.recorder.boosted_ns()),
                  h.timeout_wakes, d.recorder.log_drops(), uint64_t(d.back_recorder.block_peak()),
                  uint64_t(d.back_recorder.scratch_peak()), uint64_t(pool.peak[0]), uint64_t(pool.peak[1]));
    return line;
}

std::string format_recorder_wakes_line(const Device& d) {
    const Recorder::Counts c = d.recorder.published_counts();
    const Handshake::Counters h = d.recorder.handshake_counts();
    char line[320];
    // Spec M18-D10: how the front and the back woke each other (thread mode; zeros in the others) and what the front
    // produced itself, as of the frame the last Swap published: check points that posted a sleeping back, ones that
    // held the post (batched wakes, spec M18-D4.6), the back's sleeps, the front's waits, and the oversize packets'
    // bytes. Census windows log these lines at their edges, so a window's counts are the difference.
    std::snprintf(line, sizeof line,
                  "d3d recorder wakes: frame %" PRIu64 ", check points %" PRIu64 ", posts %" PRIu64
                  ", held posts %" PRIu64 ", back sleeps %" PRIu64 ", front waits %" PRIu64 " (%.2f ms)"
                  ", timeout wakes %" PRIu64 ", oversize %" PRIu64 " (%.2f MiB)",
                  published_draw_totals().frames, h.check_points, h.posts, h.held_posts, h.back_sleeps, h.front_waits,
                  ms(h.front_wait_ns), h.timeout_wakes, c.oversize, double(c.oversize_bytes) / (1024.0 * 1024.0));
    return line;
}

std::string format_recorder_faults_line(const Device& d) {
    char line[256];
    // The back's allocations that would reach newlib's heap after it produced frame 600, and each kind's count since
    // the first frame (spec M18-D4.6). Lost wakes: the handshake's (thread mode; 0 in the others).
    const BackAllocations a = d.back_recorder.allocations();
    std::snprintf(line, sizeof line,
                  "d3d recorder faults: lost wakes %" PRIu64 ", foreign entries %" PRIu64
                  ", back heap allocations after frame 600 %" PRIu64 " (pool %" PRIu64 ", scratch %" PRIu64
                  ", block %" PRIu64 ")",
                  d.recorder.handshake_counts().lost_wakes, foreign_entries(), a.after_frame_600, a.pool_fallbacks,
                  a.scratch_growths, a.block_misses);
    return line;
}

void log_recorder_lines(const Device& d) {
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_recorder_line(d).c_str());
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_recorder_wakes_line(d).c_str());
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_recorder_faults_line(d).c_str());
    xkrnl::log(xkrnl::LogLevel::Info, "%s", format_resident_line(d).c_str());
    const std::string front = front_log_line();   // spec M26; empty in inline mode
    if (!front.empty()) xkrnl::log(xkrnl::LogLevel::Info, "%s", front.c_str());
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
