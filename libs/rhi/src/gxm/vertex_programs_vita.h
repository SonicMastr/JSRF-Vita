#pragma once
#include "vertex_keys.h"
#include "fragment_programs_vita.h"
#include "memory_vita.h"
#include "combiner_programs_vita.h"

namespace rhi::gxm {
struct VertexStatistics {
    uint64_t gpu_draws = 0, cpu_draws = 0, bank_misses = 0, numeric_rejections = 0, budget_rejections = 0;
};
class VertexPrograms {
public:
    bool initialize(SceGxmShaderPatcher*, GxmVertexBank, const std::array<SceGxmShaderPatcherId,4>&, std::string&);
    // Missing entries, numeric domains and exhausted CPU keys select fallback
    // before any submission. Driver failures are terminal and retain handles
    // for context-drained teardown; never retry a partially patched program.
    PrepareResult prepare(const FrameList&, std::vector<std::optional<unsigned>>&, std::string&, const std::vector<CombinerSelection>& = {});
    SceGxmVertexProgram* vertex(unsigned i) const { return variants_[i].vertex; }
    SceGxmFragmentProgram* fragment(unsigned i) const { return variants_[i].fragment; }
    bool uniforms(SceGxmContext*, unsigned, const DrawCall&, std::string&);
    bool zero_stream(SceGxmContext*, std::string&);
    void reset(); // Drain and destroy the owning context first.
    const VertexStatistics& statistics() const { return statistics_; }
    unsigned size() const { return keys_.size(); }
private:
    bool create(unsigned, const VertexKey&, const VertexProgramSnapshot&, std::string&, SceGxmShaderPatcherId);
    struct Variant {
        SceGxmShaderPatcherId id = nullptr;
        SceGxmVertexProgram* vertex = nullptr;
        SceGxmFragmentProgram* fragment = nullptr;
        const SceGxmProgramParameter* target = nullptr;
        std::array<const SceGxmProgramParameter*,4> uv{};
        std::vector<const SceGxmProgramParameter*> constants;
        bool relative = false;
    };
    SceGxmShaderPatcher* patcher_ = nullptr;
    GxmVertexBank bank_;
    VertexBankMatches matches_;
    std::array<SceGxmShaderPatcherId,4> fragment_ids_{};
    VertexKeys keys_;
    std::array<Variant,kMaxVertexPrograms> variants_{};
    MappedMemory zero_;
    VertexStatistics statistics_;
};
} // namespace rhi::gxm
