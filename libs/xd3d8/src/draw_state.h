#pragma once
// The rhi state of the next draw, built from what the game can read back (spec M3b §4.3 "Snapshot at each draw"):
// D3D_g_RenderState, D3D_g_DeferredTextureState, the bound textures and the viewport.
#include <rhi/rhi.h>

#include "device.h"

namespace xd3d8::detail {

// Blend, colour mask, depth, stencil and cull. Xbox values are GL enums (facts §7) and map one to one. A value with no
// rhi equivalent warns once (the line starts "render state <NAME>"), sets *unmapped (the caller skips the draw with
// reason "state", spec §4.3) and leaves that field at its rhi default.
rhi::PipelineState pipeline_state(const Device& d, bool* unmapped = nullptr);

// The pixel stages and the alpha test of the key (key.stages, key.alpha_test); the vertex fields are the caller's.
// rhi stage n is D3D stage n. Unsupported ops warn and are approximated, so it always returns true. With a pixel shader
// set, the key selects the register combiners (key.combiners, key.combiner_textures; spec M5-D1) instead.
bool pixel_key(const Device& d, rhi::ProgramKey& key);

// The register-combiner configuration of a draw with a pixel shader (spec M5-D3): D3D_g_RenderState[0..56] (the
// definition's first 0x39 dwords, constants included), PSTEXTUREMODES, PSInputTexture's stage 2/3 fields, each stage's
// BUMPENVMAT, SPECULARENABLE, FOGENABLE and FOGCOLOR.
rhi::CombinerUniforms combiner_uniforms(const Device& d);

// ALPHAREF / 255, the alpha test's reference (spec §4.3 "Alpha test").
rhi::PixelUniforms pixel_uniforms(const Device& d);

// Whether a keyed stage reads its texture: a used argument is TEXTURE, or the op is BLENDTEXTUREALPHA (which blends
// by the texture's alpha). A draw fills TextureBinding n exactly when this holds for stages[n].
bool stage_uses_texture(const rhi::StageKey& stage);

// MINFILTER, MAGFILTER, MIPFILTER, ADDRESSU, ADDRESSV and MIPMAPLODBIAS of `stage`.
rhi::Sampler sampler(const Device& d, int stage);

// The rhi viewport of a fixed-function draw (plan ruling R7, spec §4.3 "Viewport"): the D3D viewport as SetViewport
// stored it (clipped to the target), shifted by kScreenSpaceOffset in x and y because the NV2A adds that offset to
// fixed-function positions too (VIEWPORT_OFFSET; facts §2), with MinZ and MaxZ as the depth range. Pre-transformed
// draws do not use it: they draw over the full surface (vertex_path.h, Task 7).
rhi::Viewport viewport(const Device& d);

}  // namespace xd3d8::detail
