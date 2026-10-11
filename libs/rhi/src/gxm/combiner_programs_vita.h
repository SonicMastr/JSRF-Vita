#pragma once
#include "fragment_programs_vita.h"
#include "texture_memory_vita.h"
#include "memory_vita.h"
#include "combiner_keys.h"

namespace rhi::gxm {
struct CombinerSelection {
    const GxmCombinerBankEntry* entry = nullptr;
    SceGxmShaderPatcherId id = nullptr;
    std::optional<unsigned> slot;
};
class CombinerPrograms {
  public:
    bool initialize(SceGxmShaderPatcher*, GxmCombinerBank, std::string&);
    bool admits(const FrameList&, std::string&) const;
    std::vector<CombinerSelection> preview(const FrameList&) const;
    PrepareResult prepare(const FrameList&, std::string&);
    bool uniforms(SceGxmContext*, const DrawCall&, const TextureDraw&, const TextureDescriptors&,
                  std::string&, unsigned draw_index);
    SceGxmVertexProgram* vertex(const DrawCall&) const;
    SceGxmFragmentProgram* fragment(const PipelineState&, unsigned draw_index) const;
    SceGxmShaderPatcherId fragment_id() const { return fragment_id_; }
    unsigned size() const { return fragments_.size() + keys_.size(); }
    const std::vector<CombinerSelection>& selections() const { return selections_; }
    uint64_t specialized_draws() const { return specialized_draws_; }
    uint64_t generic_draws() const { return generic_draws_; }
    uint64_t bank_misses() const { return bank_misses_; }
    uint64_t budget_rejections() const { return budget_rejections_; }
    void reset(); // Context drained and unbound by owner.
  private:
    void plan(const FrameList&, CombinerKeys&, std::vector<CombinerSelection>&, std::vector<bool>&) const;
    bool create(unsigned, const CombinerProgramKey&, std::string&);
    bool specialized_uniforms(SceGxmContext*, const DrawCall&, const TextureDraw&, unsigned, std::string&);
    struct Source {
        const GxmCombinerBankEntry* entry = nullptr;
        SceGxmShaderPatcherId id = nullptr;
        std::array<const SceGxmProgramParameter*, 36> uniforms{};
    };
    struct Material {
        unsigned source = 0;
        SceGxmFragmentProgram* program = nullptr;
    };
    GxmCombinerBank bank_;
    const SceGxmProgram* vertex_definition_ = nullptr;
    CombinerKeys keys_;
    std::array<Source, 32> sources_{};
    unsigned source_count_ = 0;
    std::array<Material, 32> materials_{};
    std::vector<CombinerSelection> selections_;
    uint64_t specialized_draws_ = 0, generic_draws_ = 0, bank_misses_ = 0, budget_rejections_ = 0;
    SceGxmShaderPatcher* patcher_ = nullptr;
    SceGxmShaderPatcherId vertex_id_ = nullptr, fragment_id_ = nullptr;
    std::array<SceGxmVertexProgram*,4> vertices_{};
    FragmentPrograms fragments_;
    std::array<const SceGxmProgramParameter*, 21> uniforms_{};
    MappedMemory white_memory_;
    SceGxmTexture white_{};
};
} // namespace rhi::gxm
