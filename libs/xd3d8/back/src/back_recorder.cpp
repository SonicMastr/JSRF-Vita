// The back's packets (spec M18-D4.1, D4.2): each makes the rhi::FrameList calls today's code made for it, in its order.
#include "xd3d8_back/back_recorder.h"

#include <algorithm>
#include <cstring>
#include <utility>

#include "xd3d8_back/vertex_program.h"

namespace xd3d8::detail {

BackRecorder::BackRecorder(const FrameSink& sink, const BackLog& log) : sink_(sink), log_(log) {
    clip_.reserve(kScratchClipVertices);
    converted_.reserve(kScratchConvertedIndices);
    compact_.reserve(kScratchCompactVertices, kScratchCompactIndices);
    scratch_bytes_seen_ = scratch_bytes();   // the reservation is not a growth
}

void BackRecorder::run(OpenFramePacket& p) {
    recording_ = sink_.acquire ? sink_.acquire(sink_.ctx) : rhi::FrameList{};
    recording_.reset();
    // Reserve recurring draw bytes, not a previous frame's one-time texture uploads. Repeating a large upload
    // reservation across queued frames exhausted the Vita host heap (M15 device memory note).
    uint64_t hint = 0;
    if (recording_.arena().capacity() < last_frame_draw_bytes_) {
        const uint64_t bytes = last_frame_draw_bytes_;
        constexpr uint64_t quantum = 1u << 20;
        // M15 memory note: adding 12.5% before MiB rounding pushed an otherwise fitting title frame into a 9 MiB
        // allocation. Large hints use the next bucket directly, including spare room when the preceding payload ends
        // exactly at a bucket boundary.
        hint = bytes >= quantum ? bytes + quantum - bytes % quantum : (bytes + bytes / 8 + 3) & ~uint64_t(3);
    }
    // An acquired arena may already fit. Keep its existing spare room instead of reallocating for a new hint.
    recording_.reserve(size_t(std::min(hint, uint64_t(recording_.arena().max_size()))), last_frame_draws_);
    recording_.begin_frame(p.frame_number);
    open_ = true;
}

void BackRecorder::run(BeginPassPacket& p) {
    recording_.begin_pass(p.target, rhi::ClearOp{});
}

void BackRecorder::run(EndPassPacket&) {
    recording_.end_pass();
}

void BackRecorder::run(ClearPacket& p) {
    recording_.clear(p.op);
}

rhi::FrameList BackRecorder::finish() {
    recording_.end_pass();
    recording_.present();
    open_ = false;
    uint64_t draw_bytes = 0;
    for (const auto& draw : recording_.draws()) {
        // Each copied vertex/index range starts on a four-byte boundary (rhi::FrameList::allocate).
        if (!draw.vertices.resident) draw_bytes += (uint64_t(draw.vertices.size) + 3) & ~uint64_t(3);   // M18-D4.11
        draw_bytes += (uint64_t(draw.indices.size) + 3) & ~uint64_t(3);
    }
    // Shared ranges can make the sum larger than the actual arena; this is only an allocation hint.
    last_frame_draw_bytes_ = size_t(std::min(draw_bytes, uint64_t(recording_.arena().size())));
    last_frame_draws_ = recording_.draws().size();
    return std::move(recording_);
}

void BackRecorder::run(PresentPacket& p) {
    // Spec M18-D0 rule 5: what this frame and those before it took from the heap is the baseline; frame 600's draws have
    // all been produced by its Present.
    if (p.frame_number == 600) {
        pool_fallbacks_at_600_.store(vertex_draw_pool().stats().heap_fallbacks, std::memory_order_relaxed);
        scratch_growths_at_600_.store(scratch_growths_.load(std::memory_order_relaxed), std::memory_order_relaxed);
        block_misses_at_600_.store(memory_.block().misses(), std::memory_order_relaxed);
        past_600_.store(true, std::memory_order_release);
    }
    const size_t scratch = scratch_bytes();
    if (scratch > scratch_peak_.load(std::memory_order_relaxed)) scratch_peak_.store(scratch, std::memory_order_relaxed);
    rhi::FrameList frame = finish();
    // Spec M18-D10: the digest is taken before the queue, which may drop the frame.
    if (sink_.finished) sink_.finished(sink_.ctx, frame);
    if (sink_.push) sink_.push(sink_.ctx, std::move(frame));
}

uint64_t BackRecorder::pool_fallbacks_after_frame_600() const {
    if (!past_600_.load(std::memory_order_acquire)) return 0;
    return vertex_draw_pool().stats().heap_fallbacks - pool_fallbacks_at_600_.load(std::memory_order_relaxed);
}

BackAllocations BackRecorder::allocations() const {
    BackAllocations a;
    a.pool_fallbacks = vertex_draw_pool().stats().heap_fallbacks;
    a.scratch_growths = scratch_growths_.load(std::memory_order_relaxed);
    a.block_misses = memory_.block().misses();
    if (past_600_.load(std::memory_order_acquire)) {
        a.after_frame_600 = (a.pool_fallbacks - pool_fallbacks_at_600_.load(std::memory_order_relaxed)) +
                            (a.scratch_growths - scratch_growths_at_600_.load(std::memory_order_relaxed)) +
                            (a.block_misses - block_misses_at_600_.load(std::memory_order_relaxed));
    }
    return a;
}

size_t BackRecorder::scratch_bytes() const {
    return clip_.capacity() * sizeof(ClipVertex) + converted_.capacity() * sizeof(uint16_t) + compact_.bytes();
}

void BackRecorder::note_scratch() {
    // The scratch keeps its capacity, so a draw that needed more than any before it shows as a larger total.
    const size_t bytes = scratch_bytes();
    if (bytes <= scratch_bytes_seen_) return;
    scratch_bytes_seen_ = bytes;
    scratch_growths_.fetch_add(1, std::memory_order_relaxed);
}

void BackRecorder::run(TextureCreatePacket& p) {
    recording_.create_texture(p.id, p.desc);
}

void BackRecorder::run(TextureUploadPacket& p) {
    // The shared overload records the TextureUpdate the copying one would ({id, mip, {0, size}, the buffer}), without a
    // copy: the front converted the level into this buffer, which nothing changes afterwards.
    recording_.update_texture(p.id, p.mip, std::move(p.pixels));
}

void BackRecorder::run(TextureDestroyPacket& p) {
    recording_.destroy_texture(p.id);
}

void BackRecorder::run(TransformPacket& p) {
    state_.transforms[p.state] = p.matrix;
}

void BackRecorder::run(MaterialPacket& p) {
    state_.material = p.material;
}

void BackRecorder::run(LightPacket& p) {
    state_.lights[p.index].light = p.light;
}

void BackRecorder::run(LightEnablePacket& p) {
    state_.lights[p.index].enabled = p.enabled;
}

void BackRecorder::run(ViewportPacket& p) {
    state_.viewport = p.viewport;
}

void BackRecorder::run(VertexConstantsPacket& p) {
    state_.write_vs_constants(p.first, p.rows.bytes, p.count);
}

void BackRecorder::run(StateBatchPacket& p) {
    const uint8_t* at = p.records.bytes;
    const uint8_t* const end = at + p.records.size;
    while (at < end) {
        uint32_t kind = 0;
        std::memcpy(&kind, at, 4);
        if (kind == kStateRecordTransform) {
            uint32_t state = 0;
            std::memcpy(&state, at + 4, 4);
            std::memcpy(&state_.transforms[state], at + 8, sizeof(D3DMATRIX));
            at += 8 + sizeof(D3DMATRIX);
        } else {
            uint32_t first = 0, count = 0;
            std::memcpy(&first, at + 4, 4);
            std::memcpy(&count, at + 8, 4);
            state_.write_vs_constants(first, at + 12, count);
            at += 12 + size_t(count) * 16;
        }
    }
}

void BackRecorder::run(DeviceParamsPacket& p) {
    state_.multisample_type = p.multisample_type;
}

void BackRecorder::run(RetirePacket& p) {
    if (messages_) messages_->post_retire(std::move(p.state));
    else p.state.reset();
}

namespace {

// Runs the body of `header` as a P on `back`, then destroys it.
template <typename P>
void run_body(BackRecorder& back, const PacketHeader& header) {
    P& body = *static_cast<P*>(PacketRing::body(&header));
    back.run(body);
    body.~P();
}

}  // namespace

void BackRecorder::execute(const PacketHeader& header) {
    switch (PacketType(header.type)) {
        case PacketType::OpenFrame: run_body<OpenFramePacket>(*this, header); return;
        case PacketType::BeginPass: run_body<BeginPassPacket>(*this, header); return;
        case PacketType::EndPass: run_body<EndPassPacket>(*this, header); return;
        case PacketType::Clear: run_body<ClearPacket>(*this, header); return;
        case PacketType::Present: run_body<PresentPacket>(*this, header); return;
        case PacketType::TextureCreate: run_body<TextureCreatePacket>(*this, header); return;
        case PacketType::TextureUpload: run_body<TextureUploadPacket>(*this, header); return;
        case PacketType::TextureDestroy: run_body<TextureDestroyPacket>(*this, header); return;
        case PacketType::Transform: run_body<TransformPacket>(*this, header); return;
        case PacketType::Material: run_body<MaterialPacket>(*this, header); return;
        case PacketType::Light: run_body<LightPacket>(*this, header); return;
        case PacketType::LightEnable: run_body<LightEnablePacket>(*this, header); return;
        case PacketType::Viewport: run_body<ViewportPacket>(*this, header); return;
        case PacketType::VertexConstants: run_body<VertexConstantsPacket>(*this, header); return;
        case PacketType::StateBatch: run_body<StateBatchPacket>(*this, header); return;
        case PacketType::DeviceParams: run_body<DeviceParamsPacket>(*this, header); return;
        case PacketType::Snapshot: run_body<SnapshotPacket>(*this, header); return;
        case PacketType::Draw: run_body<DrawPacket>(*this, header); return;
        case PacketType::Immediate: run_body<ImmediatePacket>(*this, header); return;
        case PacketType::ViewportConstants: run_body<ViewportConstantsPacket>(*this, header); return;
        case PacketType::Retire: run_body<RetirePacket>(*this, header); return;
        case PacketType::Freeze: run_body<FreezePacket>(*this, header); return;
        default: break;
    }
    log_.warn_once("BackRecorder::execute", header.type, "a packet type the back does not run; ignored");
}

}  // namespace xd3d8::detail
