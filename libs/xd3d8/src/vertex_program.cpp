// Draws with NV2A vertex programs (spec M3b §4.5): the front's refusals (spec M18-D4.1). Production is the back's
// (xd3d8_back/vertex_program.h).
#include "vertex_program.h"

#include <rhi/vertex_payload.h>
#include <xkrnl/log.h>
#include <xplat/profile.h>

#include <limits>
#include <string>

#include "draw_state.h"
#include "kernel_log.h"

namespace xd3d8::detail {

bool refused_before_constants(const VertexShaderState& shader, uint32_t stride, bool gpu, SkipReason& reason) {
    if (!shader.decoded) {   // CreateVertexShader warned once with the decoder's reason
        reason = SkipReason::Vsh;
        return true;
    }
    if (!shader.inputs_ok) {   // likewise for the declaration
        reason = SkipReason::Decl;
        return true;
    }
    if (shader.inputs.size > stride) {
        xkrnl::warn_once("D3DDevice_SetStreamSource", stride,
                         "stream stride shorter than the vertex shader's declaration; draws with it are skipped (decl)");
        reason = SkipReason::Decl;
        return true;
    }
    // GPU-only270: reference-interpreter coverage cannot veto GPU lowering.
    if (!gpu && shader.prepared.unsupported) {
        const std::string what = std::string("the vertex program uses ") + shader.prepared.unsupported +
                                 ", which the interpreter does not implement; draws with it are skipped (vsh)";
        xkrnl::warn_once("xshader::run", shader.handle, what.c_str());
        reason = SkipReason::Vsh;
        return true;
    }
    return false;
}

bool refused_after_constants(const VertexShaderState& shader, uint32_t stride, bool gpu, const ClipTarget& target,
                             bool compacted, SkipReason& reason) {
    if (gpu) {
        if (!shader.gpu_program) {
            const std::string what = std::string(gpu_vertex_program_failure(shader.handle)) + "; draw skipped (vsh)";
            xkrnl::warn_once("GPU vertex recording", shader.handle, what.c_str());
            reason = SkipReason::Vsh;
            return true;
        }
        if (stride > std::numeric_limits<uint16_t>::max()) {
            xkrnl::warn_once("GPU vertex recording", shader.handle,
                "guest stride exceeds the RHI GPU layout; draw skipped (decl)");
            reason = SkipReason::Decl;
            return true;
        }
        // rhi::VertexDrawData::create_deferred's one refusal a draw with a program can meet; the back makes the draw's
        // data (from the pool) only after this, so the decision is the front's and its warning is today's.
        if (!rhi::VertexDrawData::valid_target(target.width, target.height, target.zscale)) {
            xkrnl::warn_once("GPU vertex recording", shader.handle,
                             "vertex snapshot has invalid target dimensions; draw skipped (range)");
            reason = SkipReason::Range;
            return true;
        }
        return false;
    }
    // Explicit CPU reference mode for diagnostics and other backends. The interpreter reads one contiguous run of
    // vertices; the recorder compacts only for GPU recording, so this does not happen.
    if (compacted) {
        xkrnl::warn_once("record_program_vertices", shader.handle,
                         "compacted vertices on the CPU vertex-program route; draw skipped (vsh)");
        reason = SkipReason::Vsh;
        return true;
    }
    return false;
}

ClipTarget clip_target(const Device& d) {
    ClipTarget t;
    target_size(d, t.width, t.height);   // the bound render target's (spec M8-D3)
    t.zscale = depth_scale(d);
    return t;
}

void write_viewport_constants(Device& d) {
    write_viewport_constants(d.back_recorder.state(), depth_scale(d), d.back_recorder.log());
}

bool record_program_vertices(Device& d, const VertexShaderState& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason,
                             const IndexedVertices* compacted) {
    const xplat::ProfileScope profile("NV2A vertex preparation and waits");
    const bool gpu = gpu_vertex_recording_enabled();
    if (refused_before_constants(shader, stride, gpu, reason)) return false;
    write_viewport_constants(d);
    const ClipTarget target = clip_target(d);
    if (refused_after_constants(shader, stride, gpu, target, compacted != nullptr, reason)) return false;
    if (!produce_program_vertices(d.back_recorder.state(), shader, vertices, stride, count, target, gpu, frame, call,
                                  d.back_recorder.log(), compacted)) {
        reason = SkipReason::Range;
        return false;
    }
    return true;
}

}  // namespace xd3d8::detail
