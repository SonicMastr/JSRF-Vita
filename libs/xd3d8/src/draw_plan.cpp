// One D3D draw, decided by the front (spec M18-D4.1; ruling R1; spec M3b §4.3 "Vertex path", §4.6; M3b-D5, M3b-D9).
// Every decision today's record_draw made is made here, at the point where it made it, with its warning: the checks
// that need no vertex data, the range check, an empty draw, the snapshot's pipeline and pixel key, the frame's opening,
// the vertex program's refusals around its viewport registers, the binds and the feedback skip. The back then produces
// the draw from the packet (draw_production.cpp).
#include "draw_plan.h"

#include <xd3d8_back/index_range.h>
#include <xd3d8_back/snapshot_delta.h>
#include <xkrnl/log.h>

#include <cstdint>
#include <cstring>

#include "change_census.h"
#include "draw_state.h"
#include "frame_builder.h"
#include "render_states.h"
#include "shaders.h"
#include "texture_cache.h"
#include "vertex_path.h"
#include "vertex_program.h"

namespace xd3d8::detail {
namespace {

// SetVertexShader takes an FVF code or a vertex-shader handle, and a handle has bit 0 set (shaders.cpp).
constexpr DWORD kVertexShaderHandleBit = 1;
// rhi indices are 16-bit, so a generated index list can address at most 65536 vertices.
constexpr uint64_t kMaxIndexableVertices = 65536;

// What a draw settles before it reads any vertex.
struct DrawSetup {
    FvfInfo fvf;
    const VertexShaderState* program = nullptr;   // a vertex-program draw (spec M3b §4.5); null for an FVF draw
    rhi::Prim prim = rhi::Prim::TriangleList;
    PrimConversion conversion = PrimConversion::Direct;
    rhi::PipelineState pipeline;
    FrontSnapshot* snapshot = nullptr;            // this draw's snapshot (draw_state.h begin_draw_snapshot)
};

// Spec M24-D0: the census's view of a draw's inputs, captured only while the census is on.
void note_draw_inputs(const Device& d) {
    ChangeCensus& census = change_census();
    if (!census.active()) return;
    DrawInputs in;
    std::memcpy(in.snapshot, shadows().bytes(kSnapshotBegin, DWORD(kSnapshotBytes)), kSnapshotBytes);
    in.vertex_shader = d.state.vertex_shader;
    in.stream_buffer = uint64_t(reinterpret_cast<uintptr_t>(d.state.streams[0].buffer));
    in.stream_stride = d.state.streams[0].stride;
    for (int n = 0; n < 4; ++n) in.textures[n] = uint64_t(reinterpret_cast<uintptr_t>(d.state.textures[n]));
    in.target = d.pass_target.color;
    in.pixel_shader = d.state.pixel_shader;
    census.on_draw(in);
}

void skip(Device& d, SkipReason reason) {
    ++d.stats.skipped[size_t(reason)];
}

void skip_range(Device& d) {
    xkrnl::warn_once("draw", 2, "vertices outside their buffer, or a buffer of unknown size; skipped (reason range)");
    skip(d, SkipReason::Range);
}

// The checks that need no vertex data. False when the draw is skipped: counted here, its cause warned once (here, by
// fvf_info or by pipeline_state).
bool prepare(Device& d, DWORD primitive, DrawSetup& s) {
    if (d.state.vertex_shader & kVertexShaderHandleBit) {
        // A vertex program (spec M3b §4.5). vertex_shader() warns once itself about a handle xd3d8 never issued. The
        // FvfInfo stays empty (stride 0), so the range check uses the stream stride alone.
        s.program = vertex_shader(d.state.vertex_shader);
        if (!s.program) {
            xkrnl::warn_once("draw", 0, "a vertex-program draw whose handle xd3d8 did not issue; skipped (reason vsh)");
            skip(d, SkipReason::Vsh);
            return false;
        }
    } else if (!fvf_info(d.state.vertex_shader, s.fvf)) {
        skip(d, SkipReason::Fvf);
        return false;
    }
    s.conversion = convert_primitive(primitive, s.prim);
    if (s.conversion == PrimConversion::Unsupported) {
        xkrnl::warn_once("draw", primitive,
                         "a primitive type outside NV097's 1..10 topology set; skipped (reason prim)");
        skip(d, SkipReason::Prim);
        return false;
    }
    // M16 remaining primitive conversions; M3b facts §5/§7. RHI has no flat/provoking-vertex or polygon
    // edge-fill contract yet. Do not expose a new topology by silently approximating these states.
    if ((primitive == 3 || primitive == 9 || primitive == 10) &&
        (render_state(66) != 0x1D01 ||
         (primitive != 3 && (render_state(120) != 0x1B02 || render_state(121) != 0x1B02)))) {
        xkrnl::warn_once("draw raster state", primitive,
                         "converted loop/quad-strip/polygon requires smooth shading and solid polygon fill; skipped (reason state)");
        skip(d, SkipReason::State);
        return false;
    }
    bool unmapped = false;
    s.snapshot = &begin_draw_snapshot(d);
    s.pipeline = cached_pipeline_state(d, *s.snapshot, unmapped);
    if (unmapped) {
        skip(d, SkipReason::State);
        return false;
    }
    return true;
}

// The vertex or index count the call draws, from `n` inputs. For converted topology the generated pattern is the whole
// draw: an empty one (a partial quad, a fan of fewer than 3 vertices) draws nothing, and must not fall back to the input
// vertex count, which would draw a stray triangle or read past the copied vertices. 0 means draw nothing. The front
// counts the pattern without making it (converted_index_count); the back makes it.
uint32_t draw_count(const DrawSetup& s, uint32_t n) {
    if (s.conversion != PrimConversion::Direct) return drawable_count(s.prim, converted_index_count(s.conversion, n));
    return drawable_count(s.prim, n);
}

// The snapshot packet, when the back has not seen this snapshot yet: before the first draw packet of its generation.
void send_snapshot(Device& d, const FrontSnapshot& snapshot) {
    if (d.snapshot_sent == snapshot.generation()) return;
    SnapshotPacket p;
    p.generation = snapshot.generation();
    p.host_inputs = snapshot.host_inputs();
    // Spec M24-D1: only the blocks that differ from what the back holds. Its copy and the front's both start zeroed.
    p.blocks = snapshot_changed_blocks(d.snapshot_back_bytes, snapshot.bytes());
    const size_t packed = pack_snapshot_blocks(snapshot.bytes(), p.blocks, d.snapshot_delta);
    apply_snapshot_blocks(d.snapshot_back_bytes, p.blocks, d.snapshot_delta);
    p.bytes = View{d.snapshot_delta, uint32_t(packed)};
    d.recorder.send(p);
    d.snapshot_sent = snapshot.generation();
}

// Today's submit() loop, the front's half: for each stage the pixel key reads a texture from, in stage order, the bind
// (its texture packets go to the back now, before the draw), then the feedback skip at the first stage whose texture is
// the pass's own target, then the size of the render target a texture's memory holds. False when the draw ends in the
// feedback skip (counted, warned once).
bool plan_binds(Device& d, const rhi::ProgramKey& key, DrawBinds& binds) {
    for (int n = 0; n < 4; ++n) {
        // Only the slots the program reads get a texture; rhi stage n is D3D stage n (draw_state.cpp).
        if (!rhi::program_reads_texture(key, n)) continue;
        binds.bound |= uint8_t(1u << n);
        D3DBaseTexture* bound = d.state.textures[n];
        const rhi::TextureId id = textures().bind(bound, d.recorder);
        binds.stages[n].texture = id;
        if (id != 0 && id == d.pass_target.color) {
            // Spec M8-D3: the draw samples the target it draws to. Legal on the NV2A, a feedback loop on a GPU.
            xkrnl::warn_once("draw", 4, "a draw samples the render target it draws to; skipped (reason feedback)");
            skip(d, SkipReason::Feedback);
            binds.feedback_stage = int8_t(n);
            return false;
        }
        if (const RenderTargets::Entry* target = bound ? d.render_targets.color_for(*bound) : nullptr) {
            binds.stages[n].target_width = target->width;
            binds.stages[n].target_height = target->height;
        }
    }
    return true;
}

// Spec M8-D3: a target with no depth surface has no depth or stencil test.
bool pass_without_depth(const Device& d) {
    return d.pass_target.color != 0 && d.pass_target.depth == 0;
}

}  // namespace

bool plan_draw(Device& d, const DrawRequest& r) {
    // First, so that prepare()'s work hides the index list's cache miss (index_range.h, prefetch_index_head).
    if (r.indices != nullptr && r.index_count != 0) prefetch_index_head(r.indices, r.index_count);
    note_draw_inputs(d);
    DrawSetup s;
    if (!prepare(d, r.primitive, s)) return false;
    const bool indexed = r.indices != nullptr;
    const uint32_t n = indexed ? r.index_count : r.vertex_count;
    if (n == 0) return false;   // D3D draws nothing either; not counted

    // The vertex range the draw reads (spec §4.3 Inputs): min..max index plus the base vertex for indexed draws.
    uint64_t lo = r.first_vertex;
    uint64_t hi = uint64_t(r.first_vertex) + n - 1;
    uint16_t smallest = 0, largest = 0;
    if (indexed) {
        index_range(r.indices, n, smallest, largest);
        lo = uint64_t(r.first_vertex) + smallest;
        hi = uint64_t(r.first_vertex) + largest;
    }
    const uint32_t stride = r.source.stride;
    const uint64_t vertex_count = hi - lo + 1;
    // Bounded by the buffer (spec §4.6): indices into reused memory (survey §7) skip the draw instead of reading past
    // it. A generated index list must also fit 16 bits.
    if (stride < s.fvf.stride || (hi + 1) * stride > r.source.readable ||
        (!indexed && s.conversion != PrimConversion::Direct && vertex_count > kMaxIndexableVertices)) {
        skip_range(d);
        return false;
    }
    // Spec M18-D0's scene signature: what this draw reads from guest memory, counted before anything is recorded.
    d.draws.run_bytes += vertex_count * stride + (indexed ? uint64_t(n) * 2 : 0);
    const uint32_t count = draw_count(s, n);
    if (count == 0) return false;   // nothing to draw: neither executed nor skipped, as for any empty draw

    // Today's begin_call: the pixel half, whose key the front computes here, so it warns for the same draws.
    const rhi::ProgramKey& key = cached_pixel_key(d, *s.snapshot);

    DrawPacket p;
    p.program = s.program;
    p.fvf = s.fvf;
    p.vertex_shader = d.state.vertex_shader;
    p.pipeline = s.pipeline;
    p.pixel_key = key;
    p.prim = s.prim;
    p.conversion = s.conversion;
    p.stride = stride;
    p.vertex_count = uint32_t(vertex_count);
    p.vertices = View{r.source.base + size_t(lo) * stride, uint32_t(size_t(vertex_count) * stride)};
    p.indexed = indexed;
    if (indexed) p.indices = View{reinterpret_cast<const uint8_t*>(r.indices), n * uint32_t(sizeof(uint16_t))};
    p.index_count = n;
    p.smallest = smallest;
    p.count = count;
    p.target = clip_target(d);

    // Today's first frame() of a draw: its vertex half's first append, or the frame argument of the program's vertices.
    ensure_frame();
    if (s.program) {
        // Spec M3b §4.5: the refusals of the program's vertices, around its viewport registers.
        p.gpu = gpu_vertex_recording_enabled();
        SkipReason reason = SkipReason::Vsh;
        if (refused_before_constants(*s.program, stride, p.gpu, reason)) {
            skip(d, reason);
            return false;
        }
        // The CPU route never compacts (the back compacts only GPU-recorded draws), so the compacted refusal cannot
        // apply here.
        if (refused_after_constants(*s.program, stride, p.gpu, p.target, false, reason)) {
            // Today's code had written the viewport registers: so does the back, and the generation stays today's.
            ViewportConstantsPacket constants;
            constants.zscale = p.target.zscale;
            d.recorder.send(constants);
            skip(d, reason);
            return false;
        }
    }
    // Spec M18-D4.11: a run the GPU reads as it is (a vertex program on the GPU, or fixed function; not XYZRHW or the CPU
    // route, which the back converts) of a quiet vertex buffer is named where it lies instead of copied.
    const bool gpu_reads_run = s.program ? p.gpu : !s.fvf.xyzrhw;
    if (gpu_reads_run && r.source.buffer && d.resident_buffers.may_name(r.source.buffer, d.frames_presented)) {
        d.resident_buffers.note_named(r.source.buffer, r.source.base, p.vertices.bytes, p.vertices.size,
                                      d.frames_presented);
        p.resident_vertices = p.vertices.bytes;
        p.vertices = View{};
    }
    const bool recorded = plan_binds(d, key, p.binds);
    p.pass_without_depth = pass_without_depth(d);
    send_snapshot(d, *s.snapshot);
    d.recorder.send(p);
    if (!recorded) return false;   // the feedback skip: the back still makes the draw's appends
    ++d.stats.executed;
    return true;
}

bool plan_immediate(Device& d) {
    note_draw_inputs(d);
    DrawSetup s;
    if (!prepare(d, d.immediate.primitive, s)) return false;
    if (s.program) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a vertex program is not drawn (the game uses FVF 0x1C4 only); skipped (reason vsh)");
        skip(d, SkipReason::Vsh);
        return false;
    }
    if (!s.fvf.xyzrhw) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a non-XYZRHW FVF is not drawn (the game uses 0x1C4 only); skipped (reason fvf)");
        skip(d, SkipReason::Fvf);
        return false;
    }
    const std::vector<ImmediateVertex>& in = d.immediate.vertices;
    const uint32_t n = uint32_t(in.size());
    if (n == 0) return false;
    if (s.conversion != PrimConversion::Direct && n > kMaxIndexableVertices) {
        skip_range(d);
        return false;
    }
    const uint32_t count = draw_count(s, n);
    if (count == 0) return false;   // nothing to draw: neither executed nor skipped, as for any empty draw

    ImmediatePacket p;
    p.target = clip_target(d);
    p.pipeline = s.pipeline;
    p.pixel_key = cached_pixel_key(d, *s.snapshot);   // today's begin_call, after the clip vertices
    p.prim = s.prim;
    p.conversion = s.conversion;
    p.vertices = View{reinterpret_cast<const uint8_t*>(in.data()), n * uint32_t(sizeof(ImmediateVertex))};
    p.vertex_count = n;
    p.count = count;
    ensure_frame();   // today's first frame(): the clip vertices' append
    const bool recorded = plan_binds(d, p.pixel_key, p.binds);
    p.pass_without_depth = pass_without_depth(d);
    send_snapshot(d, *s.snapshot);
    d.recorder.send(p);
    if (!recorded) return false;
    ++d.stats.executed;
    return true;
}

}  // namespace xd3d8::detail
