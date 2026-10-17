#include "rhi/vertex_payload.h"
#include <xshader/vertex_domain.h>
#include <xshader/cg_vertex.h>
#include <utility>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace rhi {
std::shared_ptr<const VertexProgramSnapshot> VertexProgramSnapshot::create_microcode(const uint32_t* words, size_t count,
    const xshader::VertexGlslLimits& limits, std::string& reason, xshader::NativeVertexKernel kernel) {
    reason.clear();
    if (!words || !count) { reason = "vertex microcode has no header"; return {}; }
    // XVS header (facts note section 3): one word plus four per instruction.
    // The decoder permits extra caller storage; a bank identity does not.
    if (count != 1 + size_t(words[0] >> 16) * 4) {
        reason = "vertex microcode size differs from its header"; return {};
    }
    std::vector<uint32_t> owned(words, words + count);
    xshader::Program program;
    if (!xshader::decode(owned.data(), owned.size(), program, reason)) return {};
    xshader::VertexGlsl lowered;
    auto bounded = limits;
    bounded.attributes = std::min(size_t(8), bounded.attributes);
    if (!xshader::build_glsl_vertex(program, bounded, lowered, reason)) return {};
    return std::shared_ptr<const VertexProgramSnapshot>(new VertexProgramSnapshot(
        std::move(program), std::move(lowered), kernel, std::move(owned)));
}
VertexProgramSnapshot::VertexProgramSnapshot(xshader::Program program, xshader::VertexGlsl lowered,
    xshader::NativeVertexKernel kernel, std::vector<uint32_t> microcode)
    : program_(std::move(program)), lowered_(std::move(lowered)), prepared_(xshader::prepare(program_)),
      native_kernel_(kernel), microcode_(std::move(microcode)) {
    // Cache declaration-independent input metadata once. GXM's offline bank
    // binds missing inputs to zero without lowering source on each draw.
    xshader::VertexCg source;
    xshader::VertexCgLimits limits;
    limits.attributes = 16; limits.constants = 192; limits.relative_constants = true;
    std::string metadata_reason;
    if (xshader::build_cg_vertex(program_, limits, source, metadata_reason))
        used_inputs_ = std::move(source.inputs);
}
bool VertexProgramSnapshot::binding_bounds_sufficient() const {
    xshader::VertexInputRanges inputs{};
    xshader::VertexConstantRanges constants{};
    constexpr float bound = 0x1p62f; // preliminary binding envelope, M16-D3
    for (auto input : lowered_.inputs) for (auto& lane : inputs[input]) lane = {-bound,bound};
    for (auto slot : lowered_.constants) for (auto& lane : constants[slot]) lane = {-bound,bound};
    std::string reason;
    return xshader::vertex_intermediates_supported(program_,inputs,constants,reason);
}
std::shared_ptr<const VertexProgramSnapshot> VertexProgramSnapshot::create(const xshader::Program& program,
    const xshader::VertexGlslLimits& limits, std::string& reason, xshader::NativeVertexKernel kernel) {
    xshader::VertexGlsl lowered;
    auto bounded = limits;
    bounded.attributes = std::min(size_t(8), bounded.attributes); // FrameList's eight-slot layout (M16-D3)
    if (!xshader::build_glsl_vertex(program, bounded, lowered, reason)) return {};
    // Private construction means no mutable producer alias can remain after
    // enqueue. Program's instruction vector is copied, never borrowed.
    return std::shared_ptr<const VertexProgramSnapshot>(new VertexProgramSnapshot(program, std::move(lowered), kernel));
}
VertexDrawData::VertexDrawData(std::shared_ptr<const VertexProgramSnapshot> shader,
    std::vector<std::array<float, 4>> constants, float width, float height, float depth_scale)
    : shader_(std::move(shader)), constants_(std::move(constants)), width_(width), height_(height), depth_scale_(depth_scale) {}
bool VertexDrawData::constants_supported() const {
    for (const auto& constant : constants_)
        if (!VertexConstantRegisters::row_supported(constant.data())) return false;
    return true;
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason) {
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants,float width,float height,float depth_scale,std::string& reason) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_owned(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4],
    float width,float height,float depth_scale,std::string& reason) {
    reason.clear();
    if (!shader) { reason = "vertex snapshot has no program"; return {}; }
    if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(depth_scale) ||
        width <= 0 || height <= 0 || depth_scale <= 0) {
        reason = "vertex snapshot has invalid target dimensions";
        return {};
    }
    // GPU-only design (2026-10-14): own every bound bit without numeric
    // classification. Only explicit reference diagnostics inspect ranges.
    std::vector<std::array<float, 4>> values(shader->lowered().constants.size());
    for (size_t i = 0; i < values.size(); ++i) {
        std::memcpy(values[i].data(), constants[shader->lowered().constants[i]], sizeof(float) * 4);
    }
    return std::shared_ptr<const VertexDrawData>(new VertexDrawData(std::move(shader), std::move(values),
        width,height,depth_scale));
}
} // namespace rhi
