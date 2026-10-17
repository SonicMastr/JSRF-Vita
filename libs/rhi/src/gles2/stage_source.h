#pragma once
// Exact stage specialization (M16-D2a). Fragment structure alone enters the
// key; vertex mode, numeric alpha reference and LOD bias remain independent.
#include <array>
#include <cstdint>
#include <string>
#include <vector>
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

// The dialect a stage program is written in. GlslEs is the production GLES2 source and stays byte-identical (M17-D9,
// pinned by test_glsl_digests.cpp); NativeCg is the Vita's offline-bank source for psp2cgc (spec M17-D9, "Stages").
// The two share the stage arithmetic and the alpha test line for line; only the vocabulary (vec4 and float4, mix and
// lerp), the sampling and the declarations differ.
enum class StageDialect { GlslEs, NativeCg };

// What the NativeCg dialect needs besides the stage key. It is plain data so that this file, which belongs to the
// portable command library, does not depend on the GXM key types; rhi::gxm::m17::build_native_cg_stage (m17/stage_cg.h)
// fills it from a FragmentProgramKey and fragment_layout(key).
struct StageCgRead {
    bool shader_bias = false;           // tex2Dbias with the stage's lod_bias_<n> field (BiasForm::ShaderBias, M17-D8 rule 3)
    bool fold_u = false, fold_v = false; // Mirror on a LINEAR colour target: fold that coordinate in the shader (M17-D7)
};
struct StageCgField {
    std::string name;      // lod_bias_<n> or alpha_threshold: the names the source reads
    uint16_t offset = 0;   // bytes from the start of the register buffer
    uint16_t size = 16;    // 16 declares a float4, 8 a float2, 4 a float
};
struct StageCgInputs {
    std::array<StageCgRead, 2> reads{};      // per stage, indexed like StageProgramKey's two stages
    std::vector<StageCgField> fields;        // the register_buffer block, in ascending offset order
};

// A complete standalone fragment: ES 1.00 for GlslEs, or a Cg program for psp2cgc `sce_fp_psp2` for NativeCg, which
// needs `cg` (a null `cg` rejects). An empty source and a reason on rejection. GlslEs ignores `cg`.
bool build_stage_source(const StageProgramKey& key, std::string& source, std::string& reason,
                        StageDialect dialect = StageDialect::GlslEs, const StageCgInputs* cg = nullptr);
} // namespace rhi::gles2
