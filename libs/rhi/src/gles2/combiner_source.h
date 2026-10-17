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

// One field of the program's single uniform block, in the layout the CPU writes (gxm/m17/uniform_plan.h,
// fragment_layout and field_name). `size` is 16 for a float4 and 4 for a float.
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
