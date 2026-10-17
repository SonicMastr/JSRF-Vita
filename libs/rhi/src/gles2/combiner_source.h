#pragma once
// Direct combiner programs: GLSL ES (M16-D2) and Cg (M17-D9). Only structural configuration
// enters this key; colors, LOD, bump matrices and alpha reference are uniforms.
#include <array>
#include <cstdint>
#include <string>
#include <vector>
#include "rhi/draw_types.h"

namespace rhi::gles2 {
struct CombinerKey {
    std::array<uint32_t, 42> words{};
    // Non-dependent reads (M16-D2b, direct_reads.h): bit n of lod_free drops stage n's LOD-bias argument, bit n of
    // unit_q its PROJECT2D divide by w. Both zero emit the original source; they stay zero with
    // JSRF_GLES2_NONDEPENDENT_READS OFF. They are kept out of `words` and belong to the GLSL dialect only: the GXM
    // bank (M17-D10) keys on `words` plus its own per-stage read bits (gxm/m17 FragmentProgramKey::reads, passed to the
    // Cg emitter as NativeCgInterface), and leaves these two zero.
    uint8_t lod_free = 0, unit_q = 0;
    bool operator==(const CombinerKey& other) const {
        return words == other.words && lod_free == other.lod_free && unit_q == other.unit_q;
    }
};
CombinerKey make_combiner_key(const DrawCall& draw);
// Sets the non-dependent read bits, keeping only those of stages the key samples (and, for unit_q, divides), so that
// two draws with the same program never differ by a bit no source reads.
void set_direct_reads(CombinerKey& key, uint8_t lod_free, uint8_t unit_q);
// Complete standalone fragment source, or false with a fallback reason and
// empty source. Does not compile or retain GL/guest state.
//
//   GlslEs     the GLSL ES 1.00 program of the GLES2 backend. Its text is pinned by tests/rhi/test_glsl_digests.cpp.
//   NativeCg   the M17 bank's Cg program (spec M17-D9). It cannot be written from a CombinerKey alone: its sampling
//              forms and its uniform block come from the program key, so it is built by build_native_cg_combiner
//              below, and build_combiner_source refuses this dialect.
//   LegacyCg   the M16 diagnostic backend's Cg (apps/gxm_smoke, tools/gxm): the same combiner math with the
//              gxm_sample software sampler and default uniforms. Kept byte-for-byte only for that backend, which M17
//              replaces; nothing new uses it.
enum class CombinerDialect { GlslEs, NativeCg, LegacyCg };
bool build_combiner_source(const CombinerKey& key, std::string& source, std::string& reason,
                           CombinerDialect dialect = CombinerDialect::GlslEs);

// ---- the M17 native Cg program (spec M17-D6, D8, D9) ----
//
// How one stage reads its texture. These are the per-stage bits of the program key (gxm/m17/program_keys.h,
// StageReadBits), restated here because gles2 cannot include the gxm layer.
struct NativeCgStageRead {
    bool shader_bias = false;   // tex2Dbias with the bias from the uniform block; otherwise tex2D (the bias is 0 or
                                // sits in the texture's control word, M17-D8 rules 1 and 2)
    bool unit_q = false;        // the coordinates have w = 1: no PROJECT2D divide
    bool fold_u = false;        // Mirror on a LINEAR colour target: fold this coordinate in the shader (M17-D7)
    bool fold_v = false;
};

// The alpha test of a NativeCg program, combiner or stage (spec M17-D1: kill/keep exactly as the byte-rounded
// floor(alpha * 255 + 0.5) against ALPHAREF). The CPU turns ALPHAREF and the compare into the float threshold(s) of the
// field alpha_threshold (gxm/m17/uniform_plan.h, alpha_byte_threshold), so the program compares `alpha` once instead of
// rounding it to a byte (a mad, a frc and a compare): `alpha >= t` is `byte >= k` for the k that t stands for. Each
// line keeps exactly the alphas the byte compare kept. Empty for Always.
//   Never, Greater, GreaterEqual   keep if alpha >= alpha_threshold                (Never's threshold is 2: keep none)
//   Less, LessEqual                keep if alpha <  alpha_threshold
//   Equal                          keep if alpha >= alpha_threshold.x && alpha < alpha_threshold.y
//   NotEqual                       keep if alpha <  alpha_threshold.x || alpha >= alpha_threshold.y
// Each is written `if (keep) {} else discard;`, which psp2cgc compiles to the compare(s) and a predicated kill, at any
// math setting. `if (!keep) discard;` costs three more instructions (it materializes the boolean: add.fx8, or.u32,
// cmp.ne.u8), and `if (alpha < t) discard;` compiles to the same kill-unless-(alpha >= t) as the first form, so the form
// that says what the hardware does is the one written. A NaN alpha is killed by every compare. The byte compare also
// killed it, except under NotEqual; a NaN cannot reach the test of a stage program (unorm texels, a COLOR0 stored as
// unsigned char4, SDK graphics guide section 5.5), and in a combiner it needs a NaN texture coordinate in
// texture mode 4 that the clamp to [0, 1] passes on.
std::string native_cg_alpha_test(CompareFunc compare, const std::string& alpha);
// The bytes of the alpha_threshold field the compare reads: 0 for Always, 8 (a float2, the low and high thresholds) for
// Equal and NotEqual, 4 (a float) otherwise.
uint16_t native_cg_alpha_threshold_bytes(CompareFunc compare);

// One field of the program's single uniform block, in the layout the CPU writes (gxm/m17/uniform_plan.h,
// fragment_layout and field_name). `size` is 16 for a float4, 8 for a float2 and 4 for a float.
struct NativeCgField {
    std::string name;
    uint16_t offset = 0;
    uint16_t size = 16;
};

struct NativeCgInterface {
    std::array<NativeCgStageRead, 4> reads{};
    std::vector<NativeCgField> fields;   // ascending offsets
};

// The complete program, or false with a reason and empty source. It declares exactly `interface.fields`, in a
// register_buffer block in that order and at those offsets (padding the 4-byte gaps between LOD-bias lanes), and fails
// when the program reads a uniform the block lacks or the block holds one the program never reads: the emitter and the
// layout have drifted apart, and a bank built from them would bind garbage.
bool build_native_cg_combiner(const CombinerKey& key, const NativeCgInterface& interface_, std::string& source,
                              std::string& reason);
} // namespace rhi::gles2
