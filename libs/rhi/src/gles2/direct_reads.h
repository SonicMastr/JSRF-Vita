#pragma once
// Non-dependent texture reads for the direct GLES2 fragment programs (spec M16-D2b, CMake option
// JSRF_GLES2_NONDEPENDENT_READS). The Vita's SGX543 prefetches a texel before the fragment program runs (a
// "non-dependent" read) only when the sample's coordinate is a varying used as it arrives: no LOD bias argument and no
// arithmetic between the varying and texture2D. psp2shaderperf on the device's translated programs counts every read
// of the current direct programs as dependent (tex2Dbias, and the combiners' projective divide).
//
// These facts decide, per draw, which stages may drop either. Each is exact: it removes only an operation that cannot
// change the texel GL returns. They are structural program-key bits, so a draw that needs the bias or the divide never
// reuses a program built without it.
#include <cstdint>
#include <functional>

#include "rhi/draw_types.h"

namespace xshader { struct Program; }

namespace rhi::gles2 {

// The setting the build chose: JSRF_GLES2_NONDEPENDENT_READS, OFF by default so that every production program source,
// and so every persistent pair identity, stays what it was until a device run qualifies the change.
#if defined(JSRF_GLES2_NONDEPENDENT_READS) && JSRF_GLES2_NONDEPENDENT_READS
constexpr bool kNondependentReadsDefault = true;
#else
constexpr bool kNondependentReadsDefault = false;
#endif

// True when a LOD bias cannot change what a texture with `sampler`'s GL filters returns. GL ES 2.0 §3.7.7-3.7.8 uses
// the LOD (bias included) for two things only: choosing a mip level, and choosing between the minification and the
// magnification filter. Both are moot when the GL min filter samples no mipmap and equals the mag filter. That is the
// case for MIPFILTER NONE, and for the game's partial mip chains, which gl_min_filter samples base-only (M16 game
// parity note) although they carry LODBIAS -0.8 (facts §8). `whole_chain` is whole_mip_chain() of the texture.
bool lod_bias_irrelevant(const Sampler& sampler, bool whole_chain);

// Bit n set when stage n's texture2D may omit its LOD bias: the stage's bias is 0, or lod_bias_irrelevant holds for
// the filters its texture will carry. GLES2 keeps filters in the texture (texture_store.h), and the backend binds stages
// 0-3 in order, so a texture two stages share samples with the last of their samplers. `whole_chain` answers for a
// texture id: 1 whole chain, 0 not, -1 unknown (the bit stays clear). Id 0 is the backend's 1x1 white texture, NEAREST
// with one level, for which a bias never matters.
uint8_t lod_free_stages(const DrawCall& draw, const std::function<int(TextureId)>& whole_chain);

// Bit n set when no instruction of `program` writes oTn.w. The NV2A output then keeps the 1.0 every output starts with
// (glsl_vertex.cpp kEntryInitialization, the CPU interpreter alike), and the pair's vertex tail scales only xy
// (programs.cpp). PROJECT2D's divide by w is then a divide by the interpolation of a constant 1.0, which the CPU
// reference (xshader::combiner::stage_values) takes as exactly 1; leaving the divide out matches the reference at least
// as closely as the divide by an interpolated value within rounding of 1.0 does.
uint8_t unwritten_texture_w(const xshader::Program& program);

}  // namespace rhi::gles2
