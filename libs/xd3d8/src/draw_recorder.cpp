// One D3D draw becomes one rhi::DrawCall (ruling R1; spec M3b §4.3 "Vertex path", §4.6; M3b-D5, M3b-D9).
#include "draw_recorder.h"

#include <xkrnl/log.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "draw_state.h"
#include "fixed_function.h"
#include "frame_builder.h"
#include "render_states.h"
#include "shaders.h"
#include "texture_cache.h"
#include "vertex_path.h"
#include "vertex_program.h"
#include <xd3d8_back/indexed_vertices.h>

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
    DrawStateCache* snapshot = nullptr;           // this draw's cached state (draw_state.h begin_draw_snapshot)
};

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
        // FvfInfo stays empty (stride 0), so record_draw's range check uses the stream stride alone.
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

// The indices a draw records (spec §4.3 Primitives): none for a direct non-indexed draw; the guest's own, rebased to
// the copied vertex range, for a direct indexed draw (written straight into the arena at submit, since this runs for
// every index of every draw); converted topologies assemble owned indices over the source sequence, or over the
// copied vertices for a non-indexed draw (M16 remaining primitive conversions).
struct DrawIndices {
    const uint16_t* source = nullptr;   // direct indexed: the guest's indices ...
    uint32_t source_count = 0;
    uint16_t base = 0;                  // ... less this (their smallest), when written
    std::vector<uint16_t> converted;    // generated topology: already rebased
    uint32_t size() const { return source ? source_count : uint32_t(converted.size()); }
};

// The smallest and largest of `n` indices (n > 0), with a plain pointer loop.
void index_range(const uint16_t* indices, uint32_t n, uint16_t& lo, uint16_t& hi) {
    lo = hi = indices[0];
    for (uint32_t k = 1; k < n; ++k) {
        if (indices[k] < lo) lo = indices[k];
        if (indices[k] > hi) hi = indices[k];
    }
}

// `n` is the number of input indices (indexed, `source` non-null, `base` their smallest) or of vertices.
DrawIndices draw_indices(PrimConversion conversion, const uint16_t* source, uint32_t n, uint16_t base) {
    DrawIndices out;
    if (conversion == PrimConversion::Direct) {
        out.source = source;
        out.source_count = source ? n : 0;
        out.base = base;
        return out;
    }
    converted_indices(conversion, n, out.converted, source, base);
    return out;
}

// Writes owned indices into the arena (spec M16 native-hierarchy, zero-base recording333). A zero base needs no
// rebase or temporary buffer. Keep source_count: primitive consumption can trim the draw without trimming its input.
// Other direct indexed draws rebase in chunks; converted topology already owns its rebased indices.
rhi::ArenaRange write_indices(const DrawIndices& indices, rhi::FrameList& f) {
    if (indices.source && indices.base == 0)
        return f.append(indices.source, size_t(indices.source_count) * sizeof(uint16_t));
    if (!indices.source) return f.append(indices.converted.data(), indices.converted.size() * sizeof(uint16_t));
    const rhi::ArenaRange range = f.allocate(size_t(indices.source_count) * sizeof(uint16_t));
    uint8_t* out = f.arena_bytes(range);
    constexpr uint32_t kChunk = 512;
    uint16_t rebased[kChunk];
    for (uint32_t first = 0; first < indices.source_count; first += kChunk) {
        const uint32_t n = std::min(kChunk, indices.source_count - first);
        const uint16_t* in = indices.source + first;
        for (uint32_t k = 0; k < n; ++k) rebased[k] = uint16_t(in[k] - indices.base);
        std::memcpy(out + size_t(first) * sizeof(uint16_t), rebased, n * sizeof(uint16_t));
    }
    return range;
}

// The vertex or index count the call draws. For converted topology the generated pattern is the whole draw: an
// empty one (a partial quad, a fan of fewer than 3 vertices) draws nothing, and must not fall back to the input
// vertex count, which would draw a stray triangle or read past the copied vertices. 0 means draw nothing.
uint32_t draw_count(const DrawSetup& s, const DrawIndices& indices, uint32_t n) {
    if (s.conversion != PrimConversion::Direct) return drawable_count(s.prim, indices.size());
    return drawable_count(s.prim, n);
}

// The coordinate set each stage reads: TEXCOORDINDEX's low word (facts §7).
void stage_tex_sets(uint32_t sets[4]) {
    for (DWORD n = 0; n < 4; ++n) sets[n] = stage_state(n, kTssTexCoordIndex) & 0xFFFF;
}

// Pre-transformed vertices (rulings R5, R7): clip space computed on the CPU, a full-surface viewport, depth 0..1.
void use_clip_vertices(const Device& d, const std::vector<ClipVertex>& clip, rhi::DrawCall& call) {
    call.vertices = frame().append(clip.data(), clip.size() * sizeof(ClipVertex));
    call.layout = clip_vertex_layout();
    call.program.vertex = rhi::VertexMode::PreTransformed;
    call.program.lighting = false;                       // XYZRHW is never lit (facts §8: the pass-through program)
    call.program.tex_source[0] = rhi::TexSource::UV0;    // the CPU put each stage's set into uv[n]
    call.program.tex_source[1] = rhi::TexSource::UV1;
    float width = 0, height = 0;
    target_size(d, width, height);
    call.viewport = rhi::Viewport{0.0f, 0.0f, width, height, 0.0f, 1.0f};
}

// The pipeline and the pixel half of the call, which every kind of draw shares. It comes before the vertex half:
// fixed_function_program reads which stages pixel_key left active (ruling R8).
rhi::DrawCall begin_call(const Device& d, const DrawSetup& s) {
    rhi::DrawCall call;
    call.pipeline = s.pipeline;
    cached_pixel_half(d, *s.snapshot, call);   // pixel_key, pixel_uniforms and the combiners' uniforms (spec M5-D1)
    return call;
}

// A fixed-function stage's coordinates scaled by (sx, sy) through its texture matrix (rhi's fixed vertex program,
// fixed.vs.hlsl stage_coordinates). With a matrix in use the program multiplies the row vector (u, v, 1, 0), or
// (normal, 1) for camera-space-normal texgen, by it; so an existing matrix gets its x and y columns scaled, and a new
// one is diag(sx, sy, 1, 1) for texgen, or for UVs the matrix that maps (u, v, 1, 0) to (u sx, v sy, 0, 1): what the
// program reads without a matrix, scaled.
void scale_by_texture_matrix(int stage, float sx, float sy, rhi::DrawCall& call) {
    float* m = call.vertex_uniforms.tex_matrix[stage];
    if (call.program.tex_matrix[stage]) {
        for (int row = 0; row < 4; ++row) {
            m[row * 4 + 0] *= sx;
            m[row * 4 + 1] *= sy;
        }
        return;
    }
    const bool texgen = call.program.tex_source[stage] == rhi::TexSource::CameraSpaceNormal;
    const float uv[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0};
    const float normal[16] = {sx, 0, 0, 0, 0, sy, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::memcpy(m, texgen ? normal : uv, sizeof uv);
    call.program.tex_matrix[stage] = true;
}

// Spec M8-D3: the NV2A addresses a linear texture in texels (0..width), and the textures that render targets are drawn
// into are linear (the character select's is LIN_R5G6B5); the GPU samples 0..1. So a stage that samples a target has
// its coordinates divided by the target's size: in the vertices xd3d8 wrote itself (pre-transformed and vertex-program
// draws, whose uv[n] is stage n's), or through the texture matrix of a fixed-function stage 0 or 1. Fixed-function
// stages 2 and 3 pass their coordinates through untouched (spec M5-D5) and are warned about.
void scale_target_coordinates(const RenderTargets::Entry& target, int stage, rhi::FrameList& f, rhi::DrawCall& call) {
    const float sx = 1.0f / float(target.width), sy = 1.0f / float(target.height);
    if (call.program.vertex == rhi::VertexMode::Nv2a) {
        call.vertex_texture_scale[stage][0] *= sx;
        call.vertex_texture_scale[stage][1] *= sy;
        return; // normalize owned shader outputs, never rewrite raw inputs
    }
    if (call.program.vertex != rhi::VertexMode::PreTransformed) {
        if (stage <= 1) scale_by_texture_matrix(stage, sx, sy, call);
        else xkrnl::warn_once("draw_target", uint32_t(stage),
                              "a fixed-function draw samples a render target in stage 2 or 3; its texel coordinates are not scaled");
        return;
    }
    uint8_t* bytes = f.arena_bytes(call.vertices);
    for (uint32_t offset = 0; offset + sizeof(ClipVertex) <= call.vertices.size; offset += sizeof(ClipVertex)) {
        ClipVertex v;
        std::memcpy(&v, bytes + offset, sizeof v);
        v.uv[stage][0] *= sx;
        v.uv[stage][1] *= sy;
        std::memcpy(bytes + offset, &v, sizeof v);
    }
}

// The rest of the call (indices, primitive, textures), then the record.
void submit(Device& d, const DrawSetup& s, const DrawIndices& indices, uint32_t count, rhi::DrawCall& call) {
    rhi::FrameList& f = frame();
    if (indices.size() != 0) call.indices = write_indices(indices, f);
    call.prim = s.prim;
    call.first = 0;
    call.count = count;
    // Only the slots the program reads get a texture; rhi stage n is D3D stage n (draw_state.cpp).
    for (int n = 0; n < 4; ++n) {
        if (!rhi::program_reads_texture(call.program, n)) continue;
        // Spec M18-D4.1: the bookkeeping is the front's; its commands reach the frame as texture packets.
        call.textures[n].texture = textures().bind(d.state.textures[n], d.recorder);
        call.textures[n].sampler = cached_sampler(d, *s.snapshot, n);
        if (call.textures[n].texture != 0 && call.textures[n].texture == d.pass_target.color) {
            // Spec M8-D3: the draw samples the target it draws to. Legal on the NV2A, a feedback loop on a GPU.
            xkrnl::warn_once("draw", 4, "a draw samples the render target it draws to; skipped (reason feedback)");
            skip(d, SkipReason::Feedback);
            return;
        }
        const D3DBaseTexture* bound = d.state.textures[n];
        if (const RenderTargets::Entry* target = bound ? d.render_targets.color_for(*bound) : nullptr)
            scale_target_coordinates(*target, n, f, call);
    }
    // Spec M8-D3: a target with no depth surface has no depth or stencil test (D3D8's SetRenderTarget(rt, NULL)); the
    // pass still has a scratch depth attachment, so the pipelines match, but nothing reads or writes it.
    if (d.pass_target.color != 0 && d.pass_target.depth == 0) {
        call.pipeline.depth_enable = false;
        call.pipeline.depth_write = false;
        call.pipeline.stencil.enable = false;
    }
    f.draw(call);
    ++d.stats.executed;
}

}  // namespace

void record_draw(Device& d, const DrawRequest& r) {
    DrawSetup s;
    if (!prepare(d, r.primitive, s)) return;
    const bool indexed = r.indices != nullptr;
    const uint32_t n = indexed ? r.index_count : r.vertex_count;
    if (n == 0) return;   // D3D draws nothing either; not counted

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
        return;
    }
    // Spec M18-D0's scene signature: what this draw reads from guest memory, counted before anything is recorded.
    d.draws.run_bytes += vertex_count * stride + (indexed ? uint64_t(n) * 2 : 0);
    DrawIndices indices = draw_indices(s.conversion, r.indices, n, smallest);
    const uint32_t count = draw_count(s, indices, n);
    if (count == 0) return;   // nothing to draw: neither executed nor skipped, as for any empty draw

    rhi::DrawCall call = begin_call(d, s);
    const uint8_t* first = r.source.base + size_t(lo) * stride;
    uint32_t recorded_vertices = uint32_t(vertex_count);
    // M16 indexed-vertex ruling: compact only experimental owned NV2A draws.
    // Shader execution has no per-vertex side effects or vertex-id input.
    // Converted indices already encode primitive order; retaining
    // their occurrences also preserves winding and provoking vertices.
    // The compacted vertices are not copied here: record_program_vertices gathers them straight into the arena.
    thread_local IndexedVertices compact;
    const IndexedVertices* compacted = nullptr;
    if (s.program && s.program->gpu_program && gpu_vertex_recording_enabled() &&
        stride <= 65535 && indices.size()) {
        const auto* input = indices.source ? indices.source : indices.converted.data();
        const uint16_t base = indices.source ? indices.base : 0;
        if (compact.compact(first, stride, recorded_vertices, input, count, base)) {
            compacted = &compact;
            recorded_vertices = compact.count();
            indices.source = compact.indices().data(); indices.source_count = count; indices.base = 0;
        }
    }
    if (s.program) {
        // Spec M3b §4.5: the program runs on the CPU over the used range, already bounds-checked above; the result is
        // pre-transformed (rulings R5, R7). Nothing is recorded before it succeeds, so a skip leaves the frame as it was.
        SkipReason reason = SkipReason::Vsh;
        if (!record_program_vertices(d, *s.program, first, stride, recorded_vertices, frame(), call, reason,
                                     compacted)) {
            skip(d, reason);
            return;
        }
    } else if (s.fvf.xyzrhw) {
        uint32_t sets[4];
        stage_tex_sets(sets);
        float width = 0, height = 0;
        target_size(d, width, height);
        const float zscale = depth_scale(d);
        // static_cast, not size_t(...): that spelling declares a function (the most vexing parse).
        std::vector<ClipVertex> clip(static_cast<size_t>(vertex_count));
        for (size_t i = 0; i < clip.size(); ++i)
            xyzrhw_vertex(first + i * stride, s.fvf, sets, width, height, zscale, clip[i]);
        use_clip_vertices(d, clip, call);
    } else {
        // Fixed function (spec §4.3, M3b-D5): the raw vertex bytes, transformed on the GPU.
        call.vertices = frame().append(first, size_t(vertex_count) * stride);
        call.layout = fvf_vertex_layout(s.fvf);
        call.layout.stride = uint16_t(stride);   // D3D steps by the stream's stride, even past the FVF's own size
        fixed_function_program(d, d.state.vertex_shader, call.program, call.vertex_uniforms);
        call.viewport = viewport(d);
    }
    submit(d, s, indices, count, call);
}

void record_immediate(Device& d) {
    DrawSetup s;
    if (!prepare(d, d.immediate.primitive, s)) return;
    if (s.program) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a vertex program is not drawn (the game uses FVF 0x1C4 only); skipped (reason vsh)");
        skip(d, SkipReason::Vsh);
        return;
    }
    if (!s.fvf.xyzrhw) {
        xkrnl::warn_once("D3DDevice_End", d.state.vertex_shader,
                         "Begin/End with a non-XYZRHW FVF is not drawn (the game uses 0x1C4 only); skipped (reason fvf)");
        skip(d, SkipReason::Fvf);
        return;
    }
    const std::vector<ImmediateVertex>& in = d.immediate.vertices;
    const uint32_t n = uint32_t(in.size());
    if (n == 0) return;
    if (s.conversion != PrimConversion::Direct && n > kMaxIndexableVertices) {
        skip_range(d);
        return;
    }
    const DrawIndices indices = draw_indices(s.conversion, nullptr, n, 0);
    const uint32_t count = draw_count(s, indices, n);
    if (count == 0) return;   // nothing to draw: neither executed nor skipped, as for any empty draw

    uint32_t sets[4];
    stage_tex_sets(sets);
    float width = 0, height = 0;
    target_size(d, width, height);
    const float zscale = depth_scale(d);
    std::vector<ClipVertex> clip(n);
    for (uint32_t i = 0; i < n; ++i) {
        const ImmediateVertex& v = in[i];
        ClipVertex& out = clip[i];
        xyzrhw_to_clip(v.position, width, height, zscale, out.position);   // VERTEX is (x, y, z, rhw) for XYZRHW
        std::copy(v.diffuse, v.diffuse + 4, out.diffuse);
        std::copy(v.specular, v.specular + 4, out.specular);
        for (int k = 0; k < 4; ++k) {
            const bool known = sets[k] < 4;   // TEXCOORD0-3
            out.uv[k][0] = known ? v.tex[sets[k]][0] : 0.0f;
            out.uv[k][1] = known ? v.tex[sets[k]][1] : 0.0f;
            out.uv[k][2] = 0.0f;
            out.uv[k][3] = 1.0f;
        }
    }
    rhi::DrawCall call = begin_call(d, s);
    use_clip_vertices(d, clip, call);
    submit(d, s, indices, count, call);
}

}  // namespace xd3d8::detail
