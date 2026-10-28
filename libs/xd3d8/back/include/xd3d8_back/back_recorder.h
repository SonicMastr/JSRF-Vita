#pragma once
// The Direct3D recorder's back (spec M18-D4.1): it runs the front's packets and makes, in today's order, every
// rhi::FrameList call today's recording code made. It owns the frame being recorded, the device state production reads
// (BackState) and its own scratch; it reads nothing else: no guest memory, no shadow, no kernel (its include fence).
//
// The front decides; the back produces. Each run(...) below is one packet's production. In `inline` mode the front
// calls them inside its own call, with direct views; from the ring (deferred and thread modes) execute() dispatches a
// packet by its type and destroys its body.
#include <rhi/rhi.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/back_memory.h"
#include "xd3d8_back/back_messages.h"
#include "xd3d8_back/back_state.h"
#include "xd3d8_back/indexed_vertices.h"
#include "xd3d8_back/packet_ring.h"
#include "xd3d8_back/packets.h"
#include "xd3d8_back/render_state_ids.h"
#include "xd3d8_back/shadow_view.h"

namespace xd3d8::detail {

// The back's one door to the FrameQueue and to the frame digest log (spec M18-D4.6, D10): plain function pointers, set
// by the front, so the back includes nothing of the host.
struct FrameSink {
    rhi::FrameList (*acquire)(void* ctx) = nullptr;             // a recording to fill: cleared storage, or a new one
    void (*finished)(void* ctx, const rhi::FrameList& frame) = nullptr;   // a frame is done, before it is handed over
    void (*push)(void* ctx, rhi::FrameList&& frame) = nullptr;  // hands a finished frame to the render thread
    void* ctx = nullptr;
};

class BackRecorder {
public:
    // Reserves the back's scratch at its peak on the PC's routes, x 1.5 (spec M18-D4.7; kScratch* below).
    BackRecorder(const FrameSink& sink, const BackLog& log);
    BackRecorder(const BackRecorder&) = delete;
    BackRecorder& operator=(const BackRecorder&) = delete;

    const BackLog& log() const { return log_; }
    // `thread` mode: the back logs through its message ring (BackMessages::log) instead of the kernel (spec M18-D4.1);
    // back to the front's kernel log when the thread goes. Set while no packet runs.
    void set_log(const BackLog& log) { log_ = log; }
    // `thread` mode: the FrameQueue's calls wrapped in the recorder's priority boost (spec M18-D4.6); the front's own
    // sink again when the thread goes. Set while no packet runs.
    const FrameSink& sink() const { return sink_; }
    void set_sink(const FrameSink& sink) { sink_ = sink; }
    BackState& state() { return state_; }
    const BackState& state() const { return state_; }

    // ---- The frame ----
    // Acquires a recording, empties it, reserves room for about the last frame's draws and begins frame
    // `frame_number` (today's open_frame before its first pass).
    void run(OpenFramePacket& p);
    void run(BeginPassPacket& p);
    void run(EndPassPacket& p);
    void run(ClearPacket& p);
    // Ends the pass, presents, notes the frame's sizes for the next reservation, then hands the frame to the digest log
    // and the queue.
    void run(PresentPacket& p);

    // ---- Textures ----
    void run(TextureCreatePacket& p);
    void run(TextureUploadPacket& p);   // the level's buffer moves into the frame
    void run(TextureDestroyPacket& p);

    // ---- Draws (draw_production.cpp) ----
    // A new snapshot of the shadows: the back keeps its own copy, and forgets the values it computed from the last one.
    void run(SnapshotPacket& p);
    // One draw, produced as today's record_draw produced it after the front's decisions: its pixel half, the vertex
    // half (the viewport registers and the program's vertices, pre-transformed XYZRHW vertices, or the raw vertices of
    // a fixed-function draw), the indices, the binds and the record, unless it ends in the feedback skip.
    void run(DrawPacket& p);
    // End: today's record_immediate after the front's decisions.
    void run(ImmediatePacket& p);
    // A vertex-program draw the front refused after the viewport registers: they are written as today's code did.
    void run(ViewportConstantsPacket& p);
    // A vertex shader DeleteVertexShader removed (spec M18-D4.4): every packet that named it ran before this one, so it
    // is freed now when the back runs on the front's thread, or posted back to the front to free (set_messages).
    void run(RetirePacket& p);
    // Spec M18-D4.11: the current recording's resident runs in the frozen span move to an arena copy of its bytes.
    void run(FreezePacket& p);
    // `thread` mode: the back's messages to the front, through which retired shaders go back (null: freed at once).
    void set_messages(BackMessages* messages) { messages_ = messages; }

    // ---- The device state production reads ----
    void run(TransformPacket& p);
    void run(MaterialPacket& p);
    void run(LightPacket& p);
    void run(LightEnablePacket& p);
    void run(ViewportPacket& p);
    void run(VertexConstantsPacket& p);
    void run(StateBatchPacket& p);   // spec M24-D3: each record as its own packet would run
    void run(DeviceParamsPacket& p);

    // Executes the packet `header` names, from the ring, and destroys its body; the caller releases it.
    void execute(const PacketHeader& header);

    // The frame being recorded (between an OpenFrame and its Present), for the draws the front still produces in one
    // piece and for the tests, which read and write it directly in `inline` mode.
    rhi::FrameList& recording() { return recording_; }
    bool recording_open() const { return open_; }
    // Today's finish_frame: ends the pass, presents and gives the frame back instead of handing it over (tests).
    rhi::FrameList finish();

    // What the back computed from its snapshots, counted (tests): snapshots received, pixel halves (pixel and combiner
    // uniforms) and samplers computed. Each is computed once per snapshot generation, on its first use.
    struct Counts {
        uint64_t snapshots = 0;
        uint64_t pixel_halves = 0;
        uint64_t samplers = 0;
    };
    const Counts& counts() const { return counts_; }
    // The most bytes the back's scratch has held (its vectors' capacity, which never shrinks), as of the last Present:
    // the `d3d recorder:` line's scratch peak. Any thread.
    size_t scratch_peak() const { return scratch_peak_.load(std::memory_order_relaxed); }
    // Spec M18-D0 rule 5, D4.6: the back's allocations that would reach newlib's heap on the draw path, by kind since
    // the first frame, and their sum since the back produced frame 600 (0 before it). The baseline is taken when the
    // back runs frame 600's Present, so a back that lags the front (deferred mode runs frame N during Swap N+1; thread
    // mode up to a frame behind) counts only its own frames after 600. Any thread.
    BackAllocations allocations() const;
    // The vertex pool's part of the frame-600 sum.
    uint64_t pool_fallbacks_after_frame_600() const;
    // The most of the back's private block in use (the d3d recorder line's `back block peak`). Any thread.
    size_t block_peak() const { return memory_.block().used(); }

private:
    // The values a run of draws shares, computed from the snapshot on first use and forgotten with it: the pixel half's
    // uniforms and the samplers (today's DrawStateCache values; the pipeline and the pixel key are the front's).
    struct SnapshotValues {
        bool has_pixel = false;
        rhi::PixelUniforms pixel_uniforms;
        rhi::CombinerUniforms combiner;     // valid when the pixel key selects the combiners
        uint8_t has_sampler = 0;            // bit n: samplers[n] is valid
        rhi::Sampler samplers[4];
    };
    // The indices a draw records (draw_production.cpp).
    struct DrawIndices;

    ShadowView shadows() const { return ShadowView(snapshot_); }
    // The pipeline and pixel half every kind of draw shares (today's begin_call).
    rhi::DrawCall begin_call(const rhi::PipelineState& pipeline, const rhi::ProgramKey& pixel_key);
    const rhi::Sampler& sampler_for(int stage);
    // Pre-transformed vertices: clip space computed on the CPU, a full-surface viewport, depth 0..1 (rulings R5, R7).
    void use_clip_vertices(const ClipTarget& target, rhi::DrawCall& call);
    // The rest of the call (indices, primitive, textures), then the record, unless the binds end in the feedback skip.
    void submit(const DrawIndices& indices, rhi::Prim prim, uint32_t count, const DrawBinds& binds,
                bool pass_without_depth, rhi::DrawCall& call);

    // Spec M18-D4.6, D4.7: the scratch's reservation. The six routes of spec M18-D0 rule 4 on the PC, deterministic, CPU
    // and GPU vertex recording, peaked at 306 pre-transformed vertices, 681 converted indices and 8,510 bytes of
    // compaction scratch; reserving 1.5 times that (rounded up) keeps the draw path free of allocations from the first
    // frame. A larger draw still grows it, and is counted.
    static constexpr uint32_t kScratchClipVertices = 512;
    static constexpr uint32_t kScratchConvertedIndices = 1024;
    static constexpr uint32_t kScratchCompactVertices = 2048;
    static constexpr uint32_t kScratchCompactIndices = 2048;
    // Counts a scratch growth when the draw just produced left the scratch larger than before (spec M18-D4.6).
    void note_scratch();
    size_t scratch_bytes() const;

    FrameSink sink_;
    BackLog log_;
    BackMessages* messages_ = nullptr;
    BackMemory memory_;                 // before state_: the light map's nodes come from its block
    BackState state_{memory_.resource()};
    // The last snapshot's bytes, its generation and host inputs (SnapshotPacket), and the values computed from them.
    uint8_t snapshot_[kSnapshotBytes] = {};
    uint64_t snapshot_generation_ = 0;
    uint32_t host_inputs_ = 0;
    SnapshotValues values_;
    Counts counts_;
    std::atomic<size_t> scratch_peak_{0};
    // The scratch's size after the last draw, and its growths (the faults line's `scratch`).
    size_t scratch_bytes_seen_ = 0;
    std::atomic<uint64_t> scratch_growths_{0};
    // Each kind's count when the back produced frame 600, published with past_600_ (a release store) for the faults
    // line, which another thread may format.
    std::atomic<uint64_t> pool_fallbacks_at_600_{0};
    std::atomic<uint64_t> scratch_growths_at_600_{0};
    std::atomic<uint64_t> block_misses_at_600_{0};
    std::atomic<bool> past_600_{false};
    // Scratch, kept from draw to draw so production allocates only when a draw is larger than any before it: the
    // compaction of an indexed NV2A draw, the pre-transformed vertices, a converted primitive's indices.
    IndexedVertices compact_;
    std::vector<ClipVertex> clip_;
    std::vector<uint16_t> converted_;
    rhi::FrameList recording_;          // the frame between OpenFrame and Present
    bool open_ = false;
    // The previous frame's recurring draw bytes and draw count (not its one-time texture uploads), for the next
    // frame's reservation (M15 device memory note).
    size_t last_frame_draw_bytes_ = 0;
    size_t last_frame_draws_ = 0;
};

}  // namespace xd3d8::detail
