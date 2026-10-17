#include "rhi/vertex_payload.h"
#include <xshader/vertex_domain.h>
#include <xshader/cg_vertex.h>
#include <utility>
#include <cmath>
#include <cstring>
#include <algorithm>

// NEON on little-endian ARM, the same guard as vertex_bounds.cpp and index_bounds.h.
#if defined(__ARM_NEON) && defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__
#include <arm_neon.h>
#define JSRF_VERTEX_PAYLOAD_NEON 1
#else
#define JSRF_VERTEX_PAYLOAD_NEON 0
#endif

namespace rhi {
namespace {
// Copies the bound constant rows into `values` and returns the largest sign-cleared lane word among them. A value is
// bounded (xshader::vertex_value_bounded) exactly when that word is at most xshader::kBoundedMagnitudeBits, so one
// maximum decides every row. The copy and the check share the loads: the Vita pays about 3.5 ms per heavy-scene frame
// for this loop written as 16 scalar operations a row (a draw binds about 150 rows; M17 notes).
uint32_t copy_rows_largest_magnitude(const float (&constants)[192][4], const std::vector<uint8_t>& slots,
                                     std::vector<std::array<float, 4>>& values) {
    uint32_t largest = 0;
#if JSRF_VERTEX_PAYLOAD_NEON
    // Pure loads, stores and integer operations: a signalling NaN in a row is neither quieted nor flagged.
    const uint32x4_t magnitude = vdupq_n_u32(0x7FFFFFFFu);
    uint32x4_t largest_rows = vdupq_n_u32(0);
    for (size_t i = 0; i < values.size(); ++i) {
        const float32x4_t row = vld1q_f32(constants[slots[i]]);
        vst1q_f32(values[i].data(), row);
        largest_rows = vmaxq_u32(largest_rows, vandq_u32(vreinterpretq_u32_f32(row), magnitude));
    }
    uint32x2_t reduced = vmax_u32(vget_low_u32(largest_rows), vget_high_u32(largest_rows));
    reduced = vpmax_u32(reduced, reduced);
    largest = vget_lane_u32(reduced, 0);
#else
    for (size_t i = 0; i < values.size(); ++i) {
        std::memcpy(values[i].data(), constants[slots[i]], sizeof(float) * 4);
        uint32_t bits[4];
        std::memcpy(bits, values[i].data(), sizeof bits);
        for (const uint32_t word : bits) {
            const uint32_t cleared = word & 0x7FFFFFFFu;
            largest = cleared > largest ? cleared : largest;
        }
    }
#endif
    return largest;
}
} // namespace

bool vertex_attributes_bounded(const uint8_t* vertices, size_t count, const VertexLayout& layout) {
    return VertexBoundsScan(layout).bounded(vertices, count);
}

bool vertex_attributes_bounded(const uint8_t* vertices, const uint16_t* order, size_t count,
                               const VertexLayout& layout) {
    return VertexBoundsScan(layout).bounded(vertices, order, count);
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
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason,attributes_bounded,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants,float width,float height,float depth_scale,std::string& reason,
    bool attributes_bounded, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason,attributes_bounded,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_owned(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4],
    float width,float height,float depth_scale,std::string& reason,bool attributes_bounded,
    uint64_t constant_generation) {
    auto pending = begin(std::move(shader),constants,width,height,depth_scale,reason,constant_generation);
    if (!pending) return {};
    return std::move(pending).finish(attributes_bounded);
}
VertexDrawData::Pending VertexDrawData::begin(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants, float width, float height, float depth_scale, std::string& reason,
    uint64_t constant_generation) {
    return begin(std::move(shader),constants.values(),width,height,depth_scale,reason,constant_generation);
}
VertexDrawData::Pending VertexDrawData::begin(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
    uint64_t constant_generation) {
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
    // attribute lane the draw reads (the producer's proof, see Pending).
    //
    // The constants are checked in the copy loop itself (copy_rows_largest_magnitude), without a call per row. A
    // snapshot with no bounded program checks nothing.
    std::vector<std::array<float, 4>> values(shader->lowered().constants.size());
    const bool candidate = shader->bounded_lowering() != nullptr;
    uint32_t largest_constant = 0;
    if (candidate) {
        largest_constant = copy_rows_largest_magnitude(constants, shader->lowered().constants, values);
    } else {
        for (size_t i = 0; i < values.size(); ++i)
            std::memcpy(values[i].data(), constants[shader->lowered().constants[i]], sizeof(float) * 4);
    }
    Pending pending;
    pending.needs_proof_ = candidate && largest_constant <= xshader::kBoundedMagnitudeBits;
    pending.data_.reset(new VertexDrawData(std::move(shader), std::move(values), width, height, depth_scale,
                                           nullptr, constant_generation));
    return pending;
}
std::shared_ptr<const VertexDrawData> VertexDrawData::Pending::finish(bool attributes_bounded) && {
    const auto& shader = *data_->shader_;
    data_->lowering_ = needs_proof_ && attributes_bounded ? shader.bounded_lowering() : &shader.lowered();
    return std::move(data_);
}
} // namespace rhi
