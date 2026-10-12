#pragma once
// Exact stage specialization (M16-D2a). Fragment structure alone enters the
// key; vertex mode, numeric alpha reference and LOD bias remain independent.
#include <array>
#include <string>
#include "rhi/draw_types.h"

namespace rhi::gles2 {
struct StageProgramKey {
    std::array<uint8_t, 13> values{};
    bool operator==(const StageProgramKey& other) const { return values == other.values; }
};
StageProgramKey make_stage_key(const ProgramKey& program);
// A complete standalone ES1.00 fragment, or an empty source and rejection.
bool build_stage_source(const StageProgramKey& key, std::string& source, std::string& reason);
} // namespace rhi::gles2
