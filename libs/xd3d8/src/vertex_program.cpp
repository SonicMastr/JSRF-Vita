// Draws with NV2A vertex programs (spec M3b §4.5): constants, interpretation, back to clip space.
#include "vertex_program.h"

#include <xkrnl/log.h>
#include <xshader/xshader.h>

#include <cstring>
#include <string>
#include <vector>

#include "declaration.h"
#include "default_state.h"
#include "guest_ptr.h"

namespace xd3d8::detail {
namespace {

constexpr int kConstantBias = 96;                          // c[-96..95] at index register + 96 (shaders.cpp)
constexpr int kViewportScaleSlot = -38 + kConstantBias;    // 58 = XFCTX_VPSCL (xemu nv2a_regs.h; facts §2)
constexpr int kViewportOffsetSlot = -37 + kConstantBias;   // 59 = XFCTX_VPOFF

// One interpreted vertex in the GPU's pre-transformed format. After the XDK fix-up, oPos.xyz are NV2A window
// coordinates and oPos.w the clip-space w (facts §2: the tail never writes w). hw_to_clip clamps w away from 0 and
// infinity as xemu's tail does (vsh-prog.c clampAwayZeroInf; vertex_path.cpp clamp_w), snaps to 1/16 pixel and maps the
// window coordinates on the full 640x480 surface (ruling R7), so no clamp is needed here. The NV2A samples texture
// stage n from oTn, so oT0/oT1 become uv0/uv1; .xy only (the game's programs write w = 1 or leave it at 1; projected
// texture coordinates are not modelled).
void to_clip_vertex(const xshader::VertexOut& o, float width, float height, float zscale, ClipVertex& v) {
    hw_to_clip(o.pos, width, height, zscale, v.position);
    std::memcpy(v.diffuse, o.d0, sizeof v.diffuse);     // already clamped to [0, 1] by the interpreter
    std::memcpy(v.specular, o.d1, sizeof v.specular);
    v.uv0[0] = o.t[0][0];
    v.uv0[1] = o.t[0][1];
    v.uv1[0] = o.t[1][0];
    v.uv1[1] = o.t[1][1];
}

}  // namespace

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
    float* scale = d.state.vs_constants[kViewportScaleSlot];
    scale[0] = sx;
    scale[1] = sy;
    scale[2] = (vp.MaxZ - vp.MinZ) * zscale;
    scale[3] = 0.0f;
    float* offset = d.state.vs_constants[kViewportOffsetSlot];
    offset[0] = sx + ox;
    offset[1] = -sy + oy;
    offset[2] = vp.MinZ * zscale;
    offset[3] = 0.0f;
}

bool record_program_vertices(Device& d, const VertexShaderRecord& shader, const uint8_t* vertices, uint32_t stride,
                             uint32_t count, rhi::FrameList& frame, rhi::DrawCall& call, SkipReason& reason) {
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
    write_viewport_constants(d);
    const float width = float(d.params.BackBufferWidth);
    const float height = float(d.params.BackBufferHeight);
    const float zscale = depth_scale(d);

    std::vector<ClipVertex> clip(count);
    xshader::VertexIn in;
    xshader::VertexOut out;
    for (uint32_t i = 0; i < count; ++i) {
        fetch_inputs(shader.inputs, vertices + size_t(i) * stride, in);
        const char* unsupported = "";
        if (!xshader::run(shader.program, d.state.vs_constants, in, out, &unsupported)) {
            const std::string what = std::string("the vertex program uses ") + unsupported +
                                     ", which the interpreter does not implement; draws with it are skipped (vsh)";
            xkrnl::warn_once("xshader::run", guest_address(&shader), what.c_str());
            reason = SkipReason::Vsh;
            return false;
        }
        to_clip_vertex(out, width, height, zscale, clip[i]);
    }

    call.vertices = frame.append(clip.data(), clip.size() * sizeof(ClipVertex));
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
