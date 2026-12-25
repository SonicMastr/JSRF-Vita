// Proving that a draw's alpha test cannot fail, so that it can use the pixel program without `discard`. A program that
// can discard makes the draw punch-through: the ISP cannot remove hidden surfaces before they are shaded (Graphics
// Internals Guide 11.2, "opaque, then punch-through, then translucent"). The game leaves the test on (a > 0) for whole
// frames, so most draws that discard never do.
//
// The proof is a lower bound of the program's output alpha: the product of the smallest alpha of every input that the
// texture stages multiply into it (texels of each sampled texture, the vertex colour, the texture factor). Anything
// else (additions, lerps, register combiners, inputs not known) proves nothing and the draw keeps its discard.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>

#include "gpu.h"
#include "source_text.h"

namespace jet2::gxm {

// Output alpha = texture[0]^n0 * ... * texture[3]^n3 * vertex^v * factor^f * (a constant of at least 1).
struct AlphaFormula {
    bool known = false;
    bool keeps_equal = false;   // the test is a >= r rather than a > r
    uint8_t texture[4] = {}, vertex = 0, factor = 0;
    uint8_t plain = 0;   // bit n: texture n is read at coordinate set n as it is, times textureScale[n] (region.h)
};
// Of a fixed-function pixel program's HLSL with an alpha test; unknown for anything else.
AlphaFormula alpha_formula(std::string_view hlsl);

// Where the alpha of a vertex program's diffuse colour comes from.
struct VertexAlpha {
    enum Kind : uint8_t { kUnknown, kOne, kConstant, kAttribute, kProduct };
    Kind kind = kUnknown;
    uint8_t attribute = 0;   // n of ATTRn
    uint16_t offset = 0;     // bytes into the vertex constants
    uint16_t factor = 0;     // kProduct: the bytes of the constant that the one at `offset` is multiplied by
};
VertexAlpha vertex_alpha(const SourceLines& source);
// The alpha that a vertex program of `from` gives every vertex with these vertex constants, at most 1 (the program
// saturates its colour). -1 when the constants do not say: an attribute, an unknown source, a constant outside the
// bytes or one that is no finite number.
float constant_vertex_alpha(const VertexAlpha& from, const void* constants, uint32_t bytes);

// The smallest alpha of a level's texels, 0 to 255, for the formats the game's textures are uploaded in.
uint8_t min_alpha_bgra8(const uint8_t* data, uint32_t width, uint32_t height, uint32_t row_pitch);
uint8_t min_alpha_bc1(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch);
uint8_t min_alpha_bc2(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch);
uint8_t min_alpha_bc3(const uint8_t* blocks, uint32_t width, uint32_t height, uint32_t row_pitch);

// The alpha of texel `i` (row by row, 0 to 15) of one block of a BC1, BC2 or BC3 level.
uint8_t block_texel_alpha(gpu::Format format, const uint8_t* block, uint32_t i);

// How many of a level's texels have alpha 0, for the census.
uint32_t zero_alpha_texels(gpu::Format format, const uint8_t* data, uint32_t width, uint32_t height, uint32_t row_pitch);

// The proof the other way round: every fragment of a draw fails the test, so the draw changes nothing at all (a
// discarded fragment writes no colour, depth or stencil) and is not submitted. The pixel program computes
// y = saturate(alpha) * 255 + 0.5 and `if (y < r + 1) discard;` for a > r, `if (y < r) discard;` for a >= r
// (tools/jet2shaders/translate.py rule_alpha_compare; r is alphaReference.x, a whole number from 0 to 255). The alpha
// is a product (AlphaFormula), so one input of exactly 0 everywhere makes it exactly 0, whatever the interpolation and
// the filtering do, as long as the other inputs are finite (0 times a NaN or an infinity is a NaN). Then y is 0.5:
// discarded by a > r for r of 0 or more, and by a >= r for r of 1 or more (r = 0 keeps it). Only exact zeros count.

// What one input of the alpha is over all of a draw's fragments.
enum class AlphaInput : uint8_t {
    kUnknown,   // may be anything, a NaN or an infinity included
    kFinite,    // at least 0 and finite
    kZero,      // exactly 0 everywhere
};
struct AlphaInputs {
    AlphaInput texture[4] = {}, vertex = AlphaInput::kUnknown, factor = AlphaInput::kUnknown;
};
// What a constant `value` is: a NaN, an infinity or a negative one is not taken.
AlphaInput alpha_input(float value);
// A vertex colour's over kept geometry, from the smallest and the largest w of its float4 (Geometry::min_w and max_w;
// a smallest of -1 marks a NaN).
AlphaInput vertex_input(float smallest, float largest);
// The vertex colour's of a program that takes it from the vertex constants (constant_vertex_alpha's sources).
AlphaInput constant_vertex_input(const VertexAlpha& from, const void* constants, uint32_t bytes);
// Whether every fragment fails the test a > reference (a >= for formula.keeps_equal): an input that the formula
// multiplies is exactly 0 everywhere, and every other one is known to be finite.
bool every_fragment_fails(const AlphaFormula& formula, const AlphaInputs& inputs, float reference);

// What was decided for a draw, for the census.
enum class AlphaDecision : uint8_t {
    kNoTest,           // the program does not discard
    kRemovedOpaque,    // the alpha cannot be 0: the program without the test
    kRemovedBlend,     // blended so that a fragment with alpha 0 changes nothing
    kRemovedRegion,    // the alpha cannot be 0 where the draw's coordinates are (region.h)
    kRemovedTriangles, // the alpha cannot be 0 where the coordinates of the draw's triangles are (region.h)
    kKeptSwitch,       // JET2_GXM_DISCARD=keep
    kKeptOtherDiscard, // alpha kill, clip planes, or another comparison
    kKeptNoVariant,    // the bank has no program without the test
    kKeptFormula,      // the alpha is not a product the analysis understands
    kKeptTexture,      // a texture has texels too close to 0, and the draw's coordinates are not bounded
    kKeptRegion,       // the same where they are: the region holds such texels
    kKeptVertex,       // the vertex colour's alpha is 0 somewhere or unknown
    kKeptUnkept,       // the vertex colour is in the draw's own vertices, which are not examined
    kKeptFactor,       // the texture factor's alpha
    kDrawsNothing,     // every fragment fails the test (every_fragment_fails): the draw is left out
    kCount
};
inline bool removes_test(AlphaDecision d) {
    return d == AlphaDecision::kRemovedOpaque || d == AlphaDecision::kRemovedBlend ||
           d == AlphaDecision::kRemovedRegion || d == AlphaDecision::kRemovedTriangles;
}

// JET2_GXM_DISCARD=keep-blended and drop-blended: two measurements of what the alpha test's discard costs in a blended
// draw (Graphics Internals Guide line 303: a pass type that goes from Discard to Translucent or Opaque is a "Flush
// All"). kKeep: every blended draw keeps the game's test, so a run of blended draws has one pass type; the picture is
// the game's. kDrop: no blended draw of a > 0 keeps it, also where it writes depth; the picture is NOT the game's
// where a fragment of alpha 0 hides something drawn later, so this is never a default.
enum class BlendedTest : uint8_t { kRules, kKeep, kDrop };
inline BlendedTest blended_test_named(const char* name) {
    if (name == nullptr) return BlendedTest::kRules;
    const std::string_view given(name);
    if (given == "keep-blended") return BlendedTest::kKeep;
    return given == "drop-blended" ? BlendedTest::kDrop : BlendedTest::kRules;
}

// Whether a fragment whose alpha is 0 leaves the target as it was, so that discarding it changes nothing: blending adds
// src * SrcAlpha (0) to a destination kept whole, and neither depth nor stencil is written for it.
enum class ZeroAlpha : uint8_t { kChangesNothing, kWritesDepthOrStencil, kBlendFactors };
ZeroAlpha zero_alpha(const gpu::State& state, bool has_depth);

// Whether a blend leaves exactly the source when its alpha is 1 (SRCALPHA/INVSRCALPHA and the like), so that such a
// draw can be drawn without blending. Only then is it opaque to the hidden-surface removal.
bool blend_copies_at_alpha_one(const gpu::State& state);

// The inputs' smallest alpha, 0 to 1; negative: not known.
struct AlphaBounds {
    float texture[4] = {-1, -1, -1, -1};
    float vertex = -1, factor = -1;
};
// Whether every fragment passes a > reference (or >=), reference 0 to 255, with 0.5/255 to spare for rounding. On
// kKept*, the first input that stands in the way.
AlphaDecision prove_alpha_test(const AlphaFormula& formula, const AlphaBounds& bounds, uint32_t reference);
// Whether every fragment's alpha is exactly 1: every input the formula multiplies is known to be 1 everywhere.
bool alpha_is_one(const AlphaFormula& formula, const AlphaBounds& bounds);

}  // namespace jet2::gxm
