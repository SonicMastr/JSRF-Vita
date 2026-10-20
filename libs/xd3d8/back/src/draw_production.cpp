// One D3D draw becomes one rhi::DrawCall (ruling R1; spec M3b §4.3 "Vertex path", §4.6; M3b-D5, M3b-D9): the back's
// production, from the front's decisions in the draw packet (spec M18-D4.1). Every rhi::FrameList call is today's
// record_draw's, in its order: the vertex half's appends, the indices' append, then the record.
#include <algorithm>
#include <cstring>
#include <vector>

#include <rhi/diffuse_alpha.h>

#include "xd3d8_back/back_recorder.h"
#include "xd3d8_back/draw_state.h"
#include "xd3d8_back/fixed_function.h"
#include "xd3d8_back/index_range.h"
#include "xd3d8_back/vertex_path.h"
#include "xd3d8_back/vertex_program.h"

namespace xd3d8::detail {

// The indices a draw records (spec §4.3 Primitives): none for a direct non-indexed draw; the guest's own, rebased to
// the copied vertex range, for a direct indexed draw (written straight into the arena at submit, since this runs for
// every index of every draw); converted topologies assemble owned indices over the source sequence, or over the
// copied vertices for a non-indexed draw (M16 remaining primitive conversions).
struct BackRecorder::DrawIndices {
    const uint16_t* source = nullptr;          // direct indexed: the guest's indices ...
    uint32_t source_count = 0;
    uint16_t base = 0;                         // ... less this (their smallest), when written
    const std::vector<uint16_t>* converted = nullptr;   // generated topology: already rebased
    uint32_t size() const { return source ? source_count : converted ? uint32_t(converted->size()) : 0; }
};

namespace {

// Writes owned indices into the arena (spec M16 native-hierarchy, zero-base recording333). A zero base needs no
// rebase or temporary buffer. Keep source_count: primitive consumption can trim the draw without trimming its input.
// Other direct indexed draws rebase in chunks; converted topology already owns its rebased indices.
template <typename Indices>
// Also gives the largest index value written, for rhi::FrameList::draw: validate compares it with the draw's vertex
// count instead of reading the indices back from the arena (uncached on the Vita). The copies take it with the NEON
// index scan over memory this thread just read (the ring's staged indices, or its own converted list); the rebasing
// loop takes it as it goes.
rhi::ArenaRange write_indices(const Indices& indices, rhi::FrameList& f, uint32_t& largest) {
    uint16_t smallest = 0, high = 0;
    if (indices.source && indices.base == 0) {
        if (indices.source_count != 0) index_range(indices.source, indices.source_count, smallest, high);
        largest = high;
        return f.append(indices.source, size_t(indices.source_count) * sizeof(uint16_t));
    }
    if (!indices.source) {
        const uint32_t count = uint32_t(indices.converted->size());
        if (count != 0) index_range(indices.converted->data(), count, smallest, high);
        largest = high;
        return f.append(indices.converted->data(), size_t(count) * sizeof(uint16_t));
    }
    const rhi::ArenaRange range = f.allocate(size_t(indices.source_count) * sizeof(uint16_t));
    uint8_t* out = f.arena_bytes(range);
    constexpr uint32_t kChunk = 512;
    uint16_t rebased[kChunk];
    uint16_t most = 0;
    for (uint32_t first = 0; first < indices.source_count; first += kChunk) {
        const uint32_t n = std::min(kChunk, indices.source_count - first);
        const uint16_t* in = indices.source + first;
        for (uint32_t k = 0; k < n; ++k) {
            rebased[k] = uint16_t(in[k] - indices.base);
            most = rebased[k] > most ? rebased[k] : most;
        }
        std::memcpy(out + size_t(first) * sizeof(uint16_t), rebased, n * sizeof(uint16_t));
    }
    largest = most;
    return range;
}

// The coordinate set each stage reads: TEXCOORDINDEX's low word (facts §7).
void stage_tex_sets(const ShadowView& shadows, uint32_t sets[4]) {
    for (DWORD n = 0; n < 4; ++n) sets[n] = shadows.stage_state(n, kTssTexCoordIndex) & 0xFFFF;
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
void scale_target_coordinates(const DrawStage& target, int stage, rhi::FrameList& f, rhi::DrawCall& call,
                              const BackLog& log) {
    const float sx = 1.0f / float(target.target_width), sy = 1.0f / float(target.target_height);
    if (call.program.vertex == rhi::VertexMode::Nv2a) {
        call.vertex_texture_scale[stage][0] *= sx;
        call.vertex_texture_scale[stage][1] *= sy;
        return; // normalize owned shader outputs, never rewrite raw inputs
    }
    if (call.program.vertex != rhi::VertexMode::PreTransformed) {
        if (stage <= 1) scale_by_texture_matrix(stage, sx, sy, call);
        else log.warn_once("draw_target", uint32_t(stage),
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

}  // namespace

void BackRecorder::run(SnapshotPacket& p) {
    std::memcpy(snapshot_, p.bytes.bytes, kSnapshotBytes);
    snapshot_generation_ = p.generation;
    host_inputs_ = p.host_inputs;
    values_ = SnapshotValues{};
    ++counts_.snapshots;
}

void BackRecorder::run(ViewportConstantsPacket& p) {
    write_viewport_constants(state_, p.zscale, log_);
}

rhi::DrawCall BackRecorder::begin_call(const rhi::PipelineState& pipeline, const rhi::ProgramKey& pixel_key) {
    rhi::DrawCall call;
    call.pipeline = pipeline;
    // The pixel half (spec M5-D1): the front's pixel key, and the uniforms computed from the snapshot on first use.
    if (!values_.has_pixel) {
        values_.pixel_uniforms = pixel_uniforms(shadows());
        if (pixel_key.combiners) values_.combiner = combiner_uniforms(shadows(), log_);
        values_.has_pixel = true;
        ++counts_.pixel_halves;
    }
    call.program = pixel_key;
    call.pixel_uniforms = values_.pixel_uniforms;
    if (pixel_key.combiners) call.combiner = values_.combiner;
    return call;
}

const rhi::Sampler& BackRecorder::sampler_for(int stage) {
    const uint8_t bit = uint8_t(1u << stage);
    if ((values_.has_sampler & bit) == 0) {
        values_.samplers[stage] = sampler(shadows(), stage, log_);
        values_.has_sampler |= bit;
        ++counts_.samplers;
    }
    return values_.samplers[stage];
}

void BackRecorder::use_clip_vertices(const ClipTarget& target, rhi::DrawCall& call) {
    call.vertices = recording_.append(clip_.data(), clip_.size() * sizeof(ClipVertex));
    call.layout = clip_vertex_layout();
    call.program.vertex = rhi::VertexMode::PreTransformed;
    call.program.lighting = false;                       // XYZRHW is never lit (facts §8: the pass-through program)
    call.program.tex_source[0] = rhi::TexSource::UV0;    // the CPU put each stage's set into uv[n]
    call.program.tex_source[1] = rhi::TexSource::UV1;
    call.viewport = rhi::Viewport{0.0f, 0.0f, target.width, target.height, 0.0f, 1.0f};
}

void BackRecorder::submit(const DrawIndices& indices, rhi::Prim prim, uint32_t count, const DrawBinds& binds,
                          bool pass_without_depth, rhi::DrawCall& call) {
    rhi::FrameList& f = recording_;
    uint32_t largest = rhi::FrameList::kLargestIndexUnknown;   // a draw without indices has none to check
    if (indices.size() != 0) call.indices = write_indices(indices, f, largest);
    call.prim = prim;
    call.first = 0;
    call.count = count;
    // The front bound the slots the program reads, in stage order (rhi stage n is D3D stage n), and decided whether a
    // stage samples the pass's own target; the back takes each stage's sampler and scales a target's coordinates as
    // today's submit did, up to that stage.
    for (int n = 0; n < 4; ++n) {
        if ((binds.bound & (1u << n)) == 0) continue;
        call.textures[n].texture = binds.stages[n].texture;
        call.textures[n].sampler = sampler_for(n);
        if (n == binds.feedback_stage) return;   // the feedback skip (spec M8-D3): the appends stay, no record
        if (binds.stages[n].target_width != 0) scale_target_coordinates(binds.stages[n], n, f, call, log_);
    }
    // Spec M8-D3: a target with no depth surface has no depth or stencil test (D3D8's SetRenderTarget(rt, NULL)); the
    // pass still has a scratch depth attachment, so the pipelines match, but nothing reads or writes it.
    if (pass_without_depth) {
        call.pipeline.depth_enable = false;
        call.pipeline.depth_write = false;
        call.pipeline.stencil.enable = false;
    }
    f.draw(call, largest);
}

void BackRecorder::run(DrawPacket& p) {
    DrawIndices indices;
    const uint16_t* guest_indices = p.indexed ? reinterpret_cast<const uint16_t*>(p.indices.bytes) : nullptr;
    if (p.conversion == PrimConversion::Direct) {
        indices.source = guest_indices;
        indices.source_count = guest_indices ? p.index_count : 0;
        indices.base = p.smallest;
    } else {
        converted_indices(p.conversion, p.index_count, converted_, guest_indices, p.smallest);
        indices.converted = &converted_;
    }
    rhi::DrawCall call = begin_call(p.pipeline, p.pixel_key);
    // Spec M18-D4.11: a resident run is read where it lies; the front sets it only for GPU-read runs (vertex programs on
    // the GPU and fixed function), never for XYZRHW or the CPU route, which convert the vertices here.
    const uint8_t* first = p.resident_vertices ? p.resident_vertices : p.vertices.bytes;
    uint32_t recorded_vertices = p.vertex_count;
    // M16 indexed-vertex ruling: compact only experimental owned NV2A draws. Shader execution has no per-vertex side
    // effects or vertex-id input. Converted indices already encode primitive order; retaining their occurrences also
    // preserves winding and provoking vertices. The compacted vertices are not copied here: production gathers them
    // straight into the arena.
    const IndexedVertices* compacted = nullptr;
    // A resident run is not compacted: the gather is a copy (spec M18-D4.11).
    if (p.program && p.program->gpu_program && p.gpu && p.stride <= 65535 && indices.size() && !p.resident_vertices) {
        const uint16_t* input = indices.source ? indices.source : indices.converted->data();
        const uint16_t base = indices.source ? indices.base : 0;
        if (compact_.compact(first, p.stride, recorded_vertices, input, p.count, base)) {
            compacted = &compact_;
            recorded_vertices = compact_.count();
            indices.source = compact_.indices().data();
            indices.source_count = p.count;
            indices.base = 0;
        }
    }
    if (p.program) {
        // Spec M3b §4.5: the program's vertices over the used range, which the front bounds-checked and whose refusals
        // it decided; the viewport registers first, as today's code wrote them.
        write_viewport_constants(state_, p.target.zscale, log_);
        if (!produce_program_vertices(state_, *p.program, first, p.stride, recorded_vertices, p.target, p.gpu,
                                      recording_, call, log_, compacted, p.resident_vertices != nullptr)) {
            note_scratch();
            return;
        }
    } else if (p.fvf.xyzrhw) {
        uint32_t sets[4];
        stage_tex_sets(shadows(), sets);
        clip_.resize(p.vertex_count);
        for (size_t i = 0; i < clip_.size(); ++i)
            xyzrhw_vertex(first + i * p.stride, p.fvf, sets, p.target.width, p.target.height, p.target.zscale, clip_[i]);
        use_clip_vertices(p.target, call);
    } else {
        // Fixed function (spec §4.3, M3b-D5): the raw vertex bytes, transformed on the GPU.
        const size_t bytes = size_t(p.vertex_count) * p.stride;
        call.vertices = p.resident_vertices ? rhi::resident_range(first, uint32_t(bytes)) : recording_.append(first, bytes);
        call.layout = fvf_vertex_layout(p.fvf);
        call.layout.stride = uint16_t(p.stride);   // D3D steps by the stream's stride, even past the FVF's own size
        fixed_function_program(shadows(), state_, p.vertex_shader, call.program, call.vertex_uniforms, log_);
        call.viewport = viewport(state_.viewport);
        // Spec M18-D4.15: the stencil shadow volumes' alpha test passes everywhere when their D3DCOLOR alpha is 255 at
        // every vertex. The bytes are read here, where they are cached (the resident guest block or the packet's
        // view); the renderer would read the arena copy uncached. Only draws the rule could use are scanned.
        rhi::prove_diffuse_alpha(call, first);
    }
    submit(indices, p.prim, p.count, p.binds, p.pass_without_depth, call);
    note_scratch();
}

void BackRecorder::run(ImmediatePacket& p) {
    DrawIndices indices;
    if (p.conversion != PrimConversion::Direct) {
        converted_indices(p.conversion, p.vertex_count, converted_);
        indices.converted = &converted_;
    }
    uint32_t sets[4];
    stage_tex_sets(shadows(), sets);
    clip_.resize(p.vertex_count);
    for (uint32_t i = 0; i < p.vertex_count; ++i) {
        ImmediateVertex v;
        std::memcpy(&v, p.vertices.bytes + size_t(i) * sizeof v, sizeof v);
        ClipVertex& out = clip_[i];
        // VERTEX is (x, y, z, rhw) for XYZRHW.
        xyzrhw_to_clip(v.position, p.target.width, p.target.height, p.target.zscale, out.position);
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
    rhi::DrawCall call = begin_call(p.pipeline, p.pixel_key);
    use_clip_vertices(p.target, call);
    submit(indices, p.prim, p.count, p.binds, p.pass_without_depth, call);
    note_scratch();
}

void BackRecorder::run(FreezePacket& p) {
    recording_.repoint_resident(p.span, p.bytes.size, p.bytes.bytes);
}

}  // namespace xd3d8::detail
