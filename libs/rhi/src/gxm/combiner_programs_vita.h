#pragma once
#include "fragment_programs_vita.h"
#include "texture_memory_vita.h"
#include "memory_vita.h"

namespace rhi::gxm {
class CombinerPrograms {
  public:
    bool initialize(SceGxmShaderPatcher *, std::string &);
    bool admits(const FrameList &frame, std::string &err) const { return fragments_.admits(frame, err); }
    PrepareResult prepare(const FrameList &frame, std::string &err) { return fragments_.prepare(frame, err); }
    bool uniforms(SceGxmContext *, const DrawCall &, const TextureDraw &, const TextureDescriptors &,
                  std::string &);
    SceGxmVertexProgram *vertex() const { return vertex_; }
    SceGxmFragmentProgram *fragment(const PipelineState &p) const { return fragments_.get(p); }
    SceGxmShaderPatcherId fragment_id() const { return fragment_id_; }
    unsigned size() const { return fragments_.size(); }
    void reset(); // Context drained and unbound by owner.
  private:
    SceGxmShaderPatcher *patcher_ = nullptr;
    SceGxmShaderPatcherId vertex_id_ = nullptr, fragment_id_ = nullptr;
    SceGxmVertexProgram *vertex_ = nullptr;
    FragmentPrograms fragments_;
    std::array<const SceGxmProgramParameter *, 19> uniforms_{};
    MappedMemory white_memory_;
    SceGxmTexture white_{};
};
} // namespace rhi::gxm
