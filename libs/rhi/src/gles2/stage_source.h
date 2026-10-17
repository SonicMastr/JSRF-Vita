#pragma once
// Exact stage specialization (M16-D2a). Fragment structure alone enters the
// key; vertex mode, numeric alpha reference and LOD bias remain independent.
#include <array>
#include <string>
#include "rhi/draw_types.h"

namespace rhi::gles2 {
struct StageProgramKey {
    std::array<uint8_t, 13> values{};
    // Non-dependent reads (M16-D2b, direct_reads.h): bit n drops stage n's LOD-bias argument. Zero emits the original
    // source, and stays zero with JSRF_GLES2_NONDEPENDENT_READS OFF.
    uint8_t lod_free = 0;
    bool operator==(const StageProgramKey& other) const {
        return values == other.values && lod_free == other.lod_free;
    }
};
StageProgramKey make_stage_key(const ProgramKey& program);
// Sets lod_free, keeping only the bits of stages the key's active operations sample.
void set_direct_reads(StageProgramKey& key, uint8_t lod_free);
// A complete standalone ES1.00 fragment, or an empty source and rejection.
bool build_stage_source(const StageProgramKey& key, std::string& source, std::string& reason);
} // namespace rhi::gles2
