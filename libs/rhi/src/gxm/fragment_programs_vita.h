#pragma once
#include "blend_keys.h"
#include <rhi/rhi.h>
#include <psp2/gxm.h>

namespace rhi::gxm {
enum class PrepareResult { Ready, BudgetExceeded, DriverFailure };
enum class FragmentFamily { Color, Point, Linear, Full };
SceGxmBlendInfo blend_info(const BlendKey&);
class FragmentPrograms {
public:
    bool initialize(SceGxmShaderPatcher* patcher, SceGxmShaderPatcherId id,
                    const SceGxmProgram* vertex, std::string& err, FragmentFamily family = FragmentFamily::Color);
    bool admits(const FrameList& frame, std::string& err, const std::vector<bool>* skip = nullptr) const;
    PrepareResult prepare(const FrameList& frame, std::string& err, const std::vector<bool>* skip = nullptr);
    SceGxmFragmentProgram* get(const PipelineState& state) const;
    void reset(); // Caller drains and unbinds its context first.
    unsigned size() const { return keys_.size(); }
private:
    bool create(unsigned slot, const BlendKey& key, std::string& err);
    bool matches(const DrawCall& draw) const;
    SceGxmShaderPatcher* patcher_ = nullptr;
    SceGxmShaderPatcherId id_ = nullptr;
    const SceGxmProgram* vertex_ = nullptr;
    BlendKeys keys_;
    FragmentFamily family_ = FragmentFamily::Color;
    std::array<SceGxmFragmentProgram*, kMaxBlendPrograms> programs_{};
};
} // namespace rhi::gxm
