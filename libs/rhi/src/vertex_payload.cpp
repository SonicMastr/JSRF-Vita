#include "rhi/vertex_payload.h"
#include <xshader/vertex_domain.h>
#include <xshader/cg_vertex.h>
#include <utility>
#include <cmath>
#include <cstring>
#include <algorithm>

namespace rhi {
bool vertex_attributes_bounded(const uint8_t* vertices, size_t count, const VertexLayout& layout) {
    return VertexBytesToProve{vertices, nullptr, count, &layout}.bounded();
}

bool vertex_attributes_bounded(const uint8_t* vertices, const uint16_t* order, size_t count,
                               const VertexLayout& layout) {
    return VertexBytesToProve{vertices, order, count, &layout}.bounded();
}

std::shared_ptr<const VertexProgramSnapshot> VertexProgramSnapshot::create_lowered(xshader::Program program,
    const xshader::VertexGlslLimits& limits, std::string& reason, xshader::NativeVertexKernel kernel,
    std::vector<uint32_t> microcode) {
    auto strict = limits;
    strict.attributes = std::min(size_t(8), strict.attributes); // FrameList's eight-slot layout (M16-D3)
    strict.arithmetic = xshader::VertexArithmetic::Strict;
    xshader::VertexGlsl lowered;
    if (!xshader::build_glsl_vertex(program, strict, lowered, reason)) return {};
    // Private construction means no mutable producer alias can remain after
    // enqueue. Program's instruction vector is owned, never borrowed.
    std::shared_ptr<VertexProgramSnapshot> snapshot(new VertexProgramSnapshot(
        std::move(program), std::move(lowered), kernel, std::move(microcode)));
    if (limits.arithmetic == xshader::VertexArithmetic::Bounded) {
        auto bounded = strict;
        bounded.arithmetic = xshader::VertexArithmetic::Bounded;
        // The same binding scan as the strict lowering, so it cannot fail here.
        if (!xshader::build_glsl_vertex(snapshot->program_, bounded, snapshot->bounded_, reason)) return {};
        snapshot->has_bounded_ = true;
    }
    return snapshot;
}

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
    return create_lowered(std::move(program), limits, reason, kernel, std::move(owned));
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
    return create_lowered(program, limits, reason, kernel, {});
}
VertexDrawData::VertexDrawData(std::shared_ptr<const VertexProgramSnapshot> shader,
    std::vector<std::array<float, 4>> constants, float width, float height, float depth_scale,
    const xshader::VertexGlsl* lowering, uint64_t constant_generation)
    : shader_(std::move(shader)), lowering_(lowering), constants_(std::move(constants)),
      width_(width), height_(height), depth_scale_(depth_scale), constant_generation_(constant_generation) {}
bool VertexDrawData::constants_supported() const {
    for (const auto& constant : constants_)
        if (!VertexConstantRegisters::row_supported(constant.data())) return false;
    return true;
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
    bool attributes_bounded, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason,attributes_bounded,nullptr,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants,float width,float height,float depth_scale,std::string& reason,
    bool attributes_bounded, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason,attributes_bounded,nullptr,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
    const VertexBytesToProve& vertex_bytes, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason,false,&vertex_bytes,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants, float width, float height, float depth_scale, std::string& reason,
    const VertexBytesToProve& vertex_bytes, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason,false,&vertex_bytes,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_owned(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4],
    float width,float height,float depth_scale,std::string& reason,bool attributes_bounded,
    const VertexBytesToProve* vertex_bytes,uint64_t constant_generation) {
    reason.clear();
    if (!shader) { reason = "vertex snapshot has no program"; return {}; }
    if (!std::isfinite(width) || !std::isfinite(height) || !std::isfinite(depth_scale) ||
        width <= 0 || height <= 0 || depth_scale <= 0) {
        reason = "vertex snapshot has invalid target dimensions";
        return {};
    }
    // GPU-only design (2026-10-14): own every bound bit without numeric
    // classification. Only explicit reference diagnostics inspect ranges.
    // Selecting the bounded program is the one exception: its exactness needs
    // every bound constant within xshader::vertex_value_bounded, and every
    // attribute lane the draw reads.
    //
    // Cheapest checks first. A draw can take the bounded program only if the
    // snapshot has one and the caller has (or can still produce) a bounded
    // verdict for its attributes. The constants are checked in the copy loop
    // itself: a value is bounded when its sign-cleared bits are at most
    // xshader::kBoundedMagnitudeBits, so the running maximum of those bits
    // decides all of them at once (the predicate vertex_value_bounded
    // computes, without a call per row). The vertex bytes are scanned last, and
    // only when everything before it passed.
    std::vector<std::array<float, 4>> values(shader->lowered().constants.size());
    const bool candidate = shader->bounded_lowering() && (vertex_bytes || attributes_bounded);
    uint32_t largest_constant = 0;
    for (size_t i = 0; i < values.size(); ++i) {
        std::memcpy(values[i].data(), constants[shader->lowered().constants[i]], sizeof(float) * 4);
        if (!candidate) continue;   // strict-only snapshots and unproven attributes check nothing
        uint32_t bits[4];
        std::memcpy(bits, values[i].data(), sizeof bits);
        for (const uint32_t word : bits) {
            const uint32_t magnitude = word & 0x7FFFFFFFu;
            largest_constant = magnitude > largest_constant ? magnitude : largest_constant;
        }
    }
    bool bounded = candidate && largest_constant <= xshader::kBoundedMagnitudeBits;
    if (bounded && vertex_bytes) bounded = vertex_bytes->bounded();
    const auto* lowering = bounded ? shader->bounded_lowering() : &shader->lowered();
    return std::shared_ptr<const VertexDrawData>(new VertexDrawData(std::move(shader), std::move(values),
        width,height,depth_scale,lowering,constant_generation));
}
} // namespace rhi
