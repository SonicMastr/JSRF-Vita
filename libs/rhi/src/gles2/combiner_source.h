#pragma once
// Direct GLSL ES combiner programs (M16-D2). Only structural configuration
// enters this key; colors, LOD, bump matrices and alpha reference are uniforms.
#include <array>
#include <string>
#include "rhi/draw_types.h"

namespace rhi::gles2 {
struct CombinerKey {
    std::array<uint32_t, 42> words{};
    bool operator==(const CombinerKey& other) const { return words == other.words; }
};
CombinerKey make_combiner_key(const DrawCall& draw);
// Complete standalone fragment source, or false with a fallback reason and
// empty source. Does not compile or retain GL/guest state.
enum class CombinerDialect { GlslEs, NativeCg };
bool build_combiner_source(const CombinerKey& key, std::string& source, std::string& reason,
                           CombinerDialect dialect = CombinerDialect::GlslEs);
} // namespace rhi::gles2
