#pragma once
// Direct GLSL ES combiner programs (M16-D2). Only structural configuration
// enters this key; colors, LOD, bump matrices and alpha reference are uniforms.
#include <array>
#include <string>
#include "rhi/draw_types.h"

namespace rhi::gles2 {
struct CombinerKey {
    std::array<uint32_t, 42> words{};
    // Non-dependent reads (M16-D2b, direct_reads.h): bit n of lod_free drops stage n's LOD-bias argument, bit n of
    // unit_q its PROJECT2D divide by w. Both zero emit the original source; they stay zero with
    // JSRF_GLES2_NONDEPENDENT_READS OFF. They are kept out of `words`, which alone key the GXM bank (M16-D2).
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
enum class CombinerDialect { GlslEs, NativeCg };
bool build_combiner_source(const CombinerKey& key, std::string& source, std::string& reason,
                           CombinerDialect dialect = CombinerDialect::GlslEs);
} // namespace rhi::gles2
