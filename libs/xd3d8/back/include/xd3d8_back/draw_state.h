#pragma once
// The rhi state of a draw, built from the D3D state the game can read back (spec M3b §4.3 "Snapshot at each draw"):
// D3D_g_RenderState and D3D_g_DeferredTextureState, through a ShadowView of the draw's snapshot (spec M18-D4.2), and the
// host inputs the pixel key reads (draw_snapshot.h snapshot_host_inputs: a pixel shader set, a texture bound per
// stage). These are pure functions of their inputs: the front calls pipeline_state and pixel_key to decide a draw
// (spec M18-D4.1), the back the rest to produce it. Every warning goes to `log`.
#include <rhi/rhi.h>
#include <xshader/combiner.h>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/d3d_layouts.h"
#include "xd3d8_back/shadow_view.h"

namespace xd3d8::detail {

// Blend, colour mask, depth, stencil and cull. Xbox values are GL enums (facts §7) and map one to one. A value with no
// rhi equivalent warns once (the line starts "render state <NAME>"), sets *unmapped (the caller skips the draw with
// reason "state", spec §4.3) and leaves that field at its rhi default.
rhi::PipelineState pipeline_state(const ShadowView& shadows, const BackLog& log, bool* unmapped = nullptr);

// The pixel stages and the alpha test of the key (key.stages, key.alpha_test); the vertex fields are the caller's.
// rhi stage n is D3D stage n. Unsupported ops warn and are approximated, so it always returns true. With a pixel shader
// set (host_inputs bit 0), the key selects the register combiners (key.combiners, key.combiner_textures; spec M5-D1)
// instead. host_inputs bit 1 + n: stage n has a texture.
bool pixel_key(const ShadowView& shadows, uint32_t host_inputs, const BackLog& log, rhi::ProgramKey& key);

// The register-combiner configuration of a draw with a pixel shader (spec M5-D3): D3D_g_RenderState[0..56] (the
// definition's first 0x39 dwords, constants included, PSInputTexture among them), PSTEXTUREMODES, each stage's
// BUMPENVMAT, SPECULARENABLE and FOGCOLOR. FOGENABLE is warned about once: fog is not drawn (M5-D4).
xshader::combiner::Config combiner_config(const ShadowView& shadows, const BackLog& log);
// The same configuration as the uniform block of rhi's combiner path.
rhi::CombinerUniforms combiner_uniforms(const ShadowView& shadows, const BackLog& log);

// ALPHAREF / 255, the alpha test's reference (spec §4.3 "Alpha test").
rhi::PixelUniforms pixel_uniforms(const ShadowView& shadows);

// MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS of `stage`.
rhi::Sampler sampler(const ShadowView& shadows, int stage, const BackLog& log);

// The rhi viewport of a fixed-function draw (plan ruling R7, spec §4.3 "Viewport"): the D3D viewport as SetViewport
// stored it (clipped to the target), shifted by kScreenSpaceOffset in x and y because the NV2A adds that offset to
// fixed-function positions too (VIEWPORT_OFFSET; facts §2), with MinZ and MaxZ as the depth range. Pre-transformed
// draws do not use it: they draw over the full surface (vertex_path.h).
rhi::Viewport viewport(const D3DVIEWPORT8& stored);

}  // namespace xd3d8::detail
