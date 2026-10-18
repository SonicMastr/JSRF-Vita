// Draws with NV2A vertex programs (spec M3b §4.5): constants, interpretation, back to clip space.
#include "vertex_program.h"

#include <xkrnl/log.h>
#include <xplat/xplat.h>
#include <xplat/profile.h>
#include <xshader/batch.h>
#include <xshader/xshader.h>
#include <rhi/vertex_payload.h>
#include <rhi/vertex_draw_pool.h>

#include <algorithm>
#include <cstring>
#include <memory>
#include <limits>
#include <string>
#include <vector>

#include "declaration.h"
#include "default_state.h"
#include "draw_state.h"
#include "vertex_workers.h"

namespace xd3d8::detail {
namespace {

constexpr int kConstantBias = 96;                          // c[-96..95] at index register + 96 (shaders.cpp)
constexpr int kViewportScaleSlot = -38 + kConstantBias;    // 58 = XFCTX_VPSCL (xemu nv2a_regs.h; facts §2)
constexpr int kViewportOffsetSlot = -37 + kConstantBias;   // 59 = XFCTX_VPOFF

// The clip-space conversion's inputs, the same for every vertex of a draw.
struct ClipSpace {
    float width, height, zscale;
};

// One interpreted vertex in the GPU's pre-transformed format. After the XDK fix-up, oPos.xyz are NV2A window
// coordinates and oPos.w the clip-space w (facts §2: the tail never writes w). hw_to_clip clamps w away from 0 and
// infinity as xemu's tail does (vsh-prog.c clampAwayZeroInf, through xshader::clamp_away_zero_inf), snaps to 1/16
// pixel and maps the window coordinates on the bound target (ruling R7; spec M8-D3), so no clamp is needed here. The NV2A samples texture
// stage n from oTn, so oT0-oT3 become uv[0-3], all four components (spec M5-D5: PROJECT2D divides by w).
void to_clip_vertex(const xshader::VertexOut& o, const ClipSpace& space, ClipVertex& v) {
    hw_to_clip(o.pos, space.width, space.height, space.zscale, v.position);
    std::memcpy(v.diffuse, o.d0, sizeof v.diffuse);     // already clamped to [0, 1] by the interpreter
    std::memcpy(v.specular, o.d1, sizeof v.specular);
    std::memcpy(v.uv, o.t, sizeof v.uv);
}

// The input registers the declaration fills (bit n: v[n]).
uint16_t declared_registers(const ShaderInputs& inputs) {
    uint16_t mask = 0;
    for (uint8_t i = 0; i < inputs.count; ++i) mask |= uint16_t(1u << inputs.registers[i].reg);
    return mask;
}

// The interpreter's scratch for one thread: a chunk of fetched inputs, their results, and the batch interpreter's
// register file. About 47 KB (the batch interpreter keeps its 24 KB on the heap too), so it lives on the heap, not
// on a thread's stack.
struct ProgramWorkspace {
    static constexpr size_t kChunk = 4 * xshader::kBatchLanes;   // vertices fetched, run and converted at a time
    xshader::VertexIn inputs[kChunk];
    xshader::VertexOut outputs[kChunk];
    xshader::BatchWorkspace batch;
};

// Runs the program for `count` vertices from `vertices` (`stride` bytes apart) and writes their ClipVertex values to
// `out` (bytes in the frame arena), a chunk at a time: fetch, run_batch, convert. The program must be one run_batch
// accepts (no unsupported op). `ws` belongs to the calling thread.
void interpret_vertices(const VertexShaderState& shader, const float (&constants)[192][4], const uint8_t* vertices,
                        uint32_t stride, uint32_t count, const ClipSpace& space, uint8_t* out, ProgramWorkspace& ws) {
    // An input the program reads but the declaration does not fill reads (0, 0, 0, 0), as it did when each draw
    // started from a fresh VertexIn. fetch_inputs never writes those registers, so clearing them once is enough.
    const uint16_t undeclared = shader.prepared.inputs_read & uint16_t(~declared_registers(shader.inputs));
    for (int reg = 0; reg < 16; ++reg) {
        if ((undeclared & (1u << reg)) == 0) continue;
        for (xshader::VertexIn& in : ws.inputs) std::memset(in.v[reg], 0, sizeof in.v[reg]);
    }
    for (uint32_t first = 0; first < count; first += uint32_t(ProgramWorkspace::kChunk)) {
        const uint32_t n = std::min(count - first, uint32_t(ProgramWorkspace::kChunk));
        for (uint32_t i = 0; i < n; ++i) fetch_inputs(shader.inputs, vertices + size_t(first + i) * stride, ws.inputs[i]);
        if (shader.native_kernel) shader.native_kernel(constants, ws.inputs, n, ws.outputs);
        else xshader::run_batch(shader.prepared, constants, ws.inputs, n, ws.outputs, ws.batch, nullptr);
        for (uint32_t i = 0; i < n; ++i) {
            ClipVertex v;
            to_clip_vertex(ws.outputs[i], space, v);
            std::memcpy(out + size_t(first + i) * sizeof v, &v, sizeof v);
        }
    }
}

// The threads that share a draw's vertices (vertex_workers.h) and one workspace per thread that runs parts (index 0:
// the game thread, which records every draw; spec M3b §4.6). Created at the first programmable draw and never
// destroyed: the process can end while the game thread is inside a draw (--run-for), and tearing the pool down under
// it would not be safe. Its threads end with the process.
struct ProgramThreads {
    VertexWorkers workers;
    std::vector<std::unique_ptr<ProgramWorkspace>> workspaces;

    explicit ProgramThreads(size_t worker_count) : workers(worker_count) {
        for (size_t thread = 0; thread <= workers.worker_count(); ++thread)
            workspaces.push_back(std::make_unique<ProgramWorkspace>());
    }
};

ProgramThreads& program_threads() {
#if defined(__vita__)
    // M15-D5: three application cores, one running the game; the system core cannot run our workers.
    static ProgramThreads* const threads = new ProgramThreads(default_worker_count(3));
#else
    static ProgramThreads* const threads = new ProgramThreads(default_worker_count(xplat_cpu_count()));
#endif
    return *threads;
}

// One draw's vertex work, as the pool's job sees it. Everything here is only read while the job runs: the program
// and declaration (fixed since CreateVertexShader), the constants (the game thread is inside the draw and changes
// nothing until run() returns), the guest's vertex bytes and the output range in the frame arena (nothing is appended
// to the arena until run() returns, so it does not move). Each part writes only its own vertices' bytes.
struct ProgramDraw {
    const VertexShaderState* shader;
    const float (*constants)[192][4];
    const uint8_t* vertices;
    uint32_t stride;
    ClipSpace space;
    uint8_t* out;
    ProgramThreads* threads;
};

void interpret_part(void* context, uint32_t first, uint32_t count, size_t thread) {
    const xplat::ProfileScope profile("NV2A vertex part");
    const ProgramDraw& draw = *static_cast<const ProgramDraw*>(context);
    interpret_vertices(*draw.shader, *draw.constants, draw.vertices + size_t(first) * draw.stride, draw.stride, count,
                       draw.space, draw.out + size_t(first) * sizeof(ClipVertex), *draw.threads->workspaces[thread]);
}

// Vertices per part: about one part per thread, in whole interpreter blocks (at least one). Most of the title's
// programmable vertices are in draws of 64-256 (facts §10), so parts must be small for every thread to get one; a
// draw of one block runs on the game thread alone.
uint32_t part_size(uint32_t count, size_t thread_count) {
    constexpr uint32_t kLanes = uint32_t(xshader::kBatchLanes);
    const uint32_t share = uint32_t((count + thread_count - 1) / thread_count);
    return std::max((share + kLanes - 1) / kLanes * kLanes, kLanes);
}

}  // namespace

rhi::VertexDrawDataPool& vertex_draw_pool() {
    // Never destroyed: a draw's data outlives its recording (the FrameQueue and the renderers keep draws), and each
    // slot goes back to the pool when its last owner lets go, which may be after any teardown. Sized by
    // kVertexDrawPoolSizes (vertex_program.h).
    static rhi::VertexDrawDataPool* const pool = new rhi::VertexDrawDataPool(kVertexDrawPoolSizes);
    return *pool;
}

void write_viewport_constants(Device& d) {
    if (d.params.MultiSampleType != kMultisampleNone)
        xkrnl::warn_once("write_viewport_constants", d.params.MultiSampleType,
                         "multisampling: c[-38]/c[-37] assume anti-aliasing scales of 1");
    const D3DVIEWPORT8& vp = d.state.viewport;
    const float zscale = depth_scale(d);   // vertex_path.h
    // FUN_0018F3B0, program branch (facts §2): sx = W * 0.5, sy = H * -0.5, offset = (X, Y) + screen-space offset.
    const float sx = float(vp.Width) * 0.5f;
    const float sy = float(vp.Height) * -0.5f;
    const float ox = float(vp.X) + kScreenSpaceOffset;
    const float oy = float(vp.Y) + kScreenSpaceOffset;
    float scale[4];
    scale[0] = sx;
    scale[1] = sy;
    scale[2] = (vp.MaxZ - vp.MinZ) * zscale;
    scale[3] = 0.0f;
    float offset[4];
    offset[0] = sx + ox;
    offset[1] = -sy + oy;
    offset[2] = vp.MinZ * zscale;
    offset[3] = 0.0f;
    // Written through write_vs_constants: this runs at every draw, and an unchanged viewport must not bump the
    // constant generation (M17-D6).
    d.state.write_vs_constants(kViewportScaleSlot,scale,1);
    d.state.write_vs_constants(kViewportOffsetSlot,offset,1);
}

bool record_program_vertices(Device& d, const VertexShaderState& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason,
                             const IndexedVertices* compacted) {
    const xplat::ProfileScope profile("NV2A vertex preparation and waits");
    if (!shader.decoded) {   // CreateVertexShader warned once with the decoder's reason
        reason = SkipReason::Vsh;
        return false;
    }
    if (!shader.inputs_ok) {   // likewise for the declaration
        reason = SkipReason::Decl;
        return false;
    }
    if (shader.inputs.size > stride) {
        xkrnl::warn_once("D3DDevice_SetStreamSource", stride,
                         "stream stride shorter than the vertex shader's declaration; draws with it are skipped (decl)");
        reason = SkipReason::Decl;
        return false;
    }
    const bool record_gpu = gpu_vertex_recording_enabled();
    // GPU-only270: reference-interpreter coverage cannot veto GPU lowering.
    if (!record_gpu && shader.prepared.unsupported) {
        const std::string what = std::string("the vertex program uses ") + shader.prepared.unsupported +
                                 ", which the interpreter does not implement; draws with it are skipped (vsh)";
        xkrnl::warn_once("xshader::run", shader.handle, what.c_str());
        reason = SkipReason::Vsh;
        return false;
    }
    write_viewport_constants(d);
    float width = 0, height = 0;
    target_size(d, width, height);   // the bound render target's (spec M8-D3)
    const ClipSpace space{width, height, depth_scale(d)};

    if (record_gpu) {
        if (!shader.gpu_program) {
            const std::string what = std::string(gpu_vertex_program_failure(shader.handle)) + "; draw skipped (vsh)";
            xkrnl::warn_once("GPU vertex recording", shader.handle, what.c_str());
            reason = SkipReason::Vsh;
            return false;
        }
        if (stride > std::numeric_limits<uint16_t>::max()) {
            xkrnl::warn_once("GPU vertex recording", shader.handle,
                "guest stride exceeds the RHI GPU layout; draw skipped (decl)");
            reason = SkipReason::Decl;
            return false;
        }
        rhi::VertexLayout layout;
        // The guest stride is 32-bit; the representability check above proves
        // that narrowing to RHI's 16-bit stride preserves it exactly.
        layout.stride = uint16_t(stride);
        for (const auto reg : shader.gpu_program->lowered().inputs) {
            for (uint8_t i = 0; i < shader.inputs.count; ++i) {
                const auto& input = shader.inputs.registers[i];
                if (input.reg != reg) continue;
                rhi::AttribType type = rhi::AttribType::Float1;
                switch (input.type) {
                    case 0x12: type = rhi::AttribType::Float1; break;
                    case 0x22: type = rhi::AttribType::Float2; break;
                    case 0x32: type = rhi::AttribType::Float3; break;
                    case 0x42: type = rhi::AttribType::Float4; break;
                    case 0x44: type = rhi::AttribType::UByte4Norm; break;
                }
                // Bind compact physical locations to sparse NV2A input
                // registers. The parsed declaration proves format/offset.
                layout.attributes[layout.count] = {rhi::AttribSlot(layout.count),type,input.offset};
                ++layout.count; break;
            }
        }
        // Bounded vertex arithmetic (JSRF_FAST_VERTEX_LOWERING): the snapshot has a bounded program only when that
        // option built it. Its exactness needs every bound constant and every float lane the GPU reads bounded. That
        // proof is the consumer's: the backend resolves it from the draw's own arena bytes (create_deferred), so the
        // game thread, which the heavy scenes bind, only owns the constants and copies the vertices. Everything that
        // can refuse the draw still runs before the arena is touched: a draw the snapshot refuses leaves it as it was.
        std::string snapshot_reason;
        // Spec M18-D4a item 1: from the pool's slots, with create_deferred's contract and result.
        auto data = vertex_draw_pool().create_deferred(shader.gpu_program,d.state.vs_constants,
            space.width,space.height,space.zscale,snapshot_reason,d.state.vs_constant_generation);
        if (!data) {
            const std::string what = snapshot_reason + "; draw skipped (range)";
            xkrnl::warn_once("GPU vertex recording", shader.handle, what.c_str());
            reason = SkipReason::Range;
            return false;
        }
        if (compacted) {
            // The used vertices, gathered once, in place (survey item 8: there is no second copy).
            // Sized from the compaction itself (its count and stride are the caller's), so the gather can never
            // write past the range. The range then holds exactly the vertices the draw uses, in first-use order,
            // which is what the consumer's attribute proof reads: a used vertex past the first compacted->count()
            // source vertices with a NaN, infinity or |x| > 2^24 lane keeps the strict program.
            call.vertices = frame.allocate(size_t(compacted->count()) * compacted->stride());
            compacted->gather(frame.arena_bytes(call.vertices));
        } else {
            call.vertices = frame.append(vertices,size_t(count)*stride);
        }
        call.layout = layout; call.vertex_data = std::move(data);
        call.viewport = {0,0,width,height,0,1};
        call.program.vertex = rhi::VertexMode::Nv2a;
        call.program.lighting = false;
        call.program.tex_source[0] = rhi::TexSource::UV0;
        call.program.tex_source[1] = rhi::TexSource::UV1;
        call.program.tex_matrix[0] = call.program.tex_matrix[1] = false;
        return true; // no input expansion, CPU program, workers or wait
    }
    // Explicit CPU reference mode for diagnostics and other backends.
    if (compacted) {
        // The interpreter reads one contiguous run of vertices; the recorder compacts only for GPU recording.
        xkrnl::warn_once("record_program_vertices", shader.handle,
                         "compacted vertices on the CPU vertex-program route; draw skipped (vsh)");
        reason = SkipReason::Vsh;
        return false;
    }
    call.vertex_data.reset();

    // The results go straight into the frame's arena (spec M3b §4.5 "Cost"): no per-draw buffer, no second copy.
    call.vertices = frame.allocate(size_t(count) * sizeof(ClipVertex));
    // Spec M3b §4.5 "Cost": the draw's vertices are shared among the worker pool and the game thread, which waits for
    // all of them before it records anything else.
    ProgramThreads& threads = program_threads();
    ProgramDraw draw{&shader, &d.state.vs_constants.values(), vertices, stride, space, frame.arena_bytes(call.vertices), &threads};
    threads.workers.run(&interpret_part, &draw, count, part_size(count, threads.workspaces.size()));
    call.layout = clip_vertex_layout();
    call.viewport = rhi::Viewport{0.0f, 0.0f, width, height, 0.0f, 1.0f};
    call.program.vertex = rhi::VertexMode::PreTransformed;
    call.program.lighting = false;
    call.program.tex_source[0] = rhi::TexSource::UV0;   // oT0
    call.program.tex_source[1] = rhi::TexSource::UV1;   // oT1
    call.program.tex_matrix[0] = false;
    call.program.tex_matrix[1] = false;
    return true;
}

}  // namespace xd3d8::detail
