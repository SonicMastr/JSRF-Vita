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
// The largest sign-cleared lane word of `count` constant rows. A value is bounded (xshader::vertex_value_bounded)
// exactly when that word is at most xshader::kBoundedMagnitudeBits, so one maximum decides every row.
uint32_t largest_magnitude(const std::array<float, 4>* rows, size_t count) {
    uint32_t largest = 0;
#if JSRF_VERTEX_PAYLOAD_NEON
    // Pure loads and integer operations: a signalling NaN in a row is neither quieted nor flagged.
    const uint32x4_t magnitude = vdupq_n_u32(0x7FFFFFFFu);
    uint32x4_t largest_rows = vdupq_n_u32(0);
    for (size_t i = 0; i < count; ++i)
        largest_rows = vmaxq_u32(largest_rows, vandq_u32(vreinterpretq_u32_f32(vld1q_f32(rows[i].data())), magnitude));
    uint32x2_t reduced = vmax_u32(vget_low_u32(largest_rows), vget_high_u32(largest_rows));
    reduced = vpmax_u32(reduced, reduced);
    largest = vget_lane_u32(reduced, 0);
#else
    for (size_t i = 0; i < count; ++i) {
        uint32_t bits[4];
        std::memcpy(bits, rows[i].data(), sizeof bits);
        for (const uint32_t word : bits) {
            const uint32_t cleared = word & 0x7FFFFFFFu;
            largest = cleared > largest ? cleared : largest;
        }
    }
#endif
    return largest;
}
bool word_bounded(uint32_t largest_magnitude) { return largest_magnitude <= xshader::kBoundedMagnitudeBits; }
bool rows_bounded(const ConstantRows& rows) {
    return largest_magnitude(rows.data(), rows.size()) <= xshader::kBoundedMagnitudeBits;
}
bool rows_bounded(const std::vector<std::array<float, 4>>& rows) {
    return largest_magnitude(rows.data(), rows.size()) <= xshader::kBoundedMagnitudeBits;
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
    // Spec M18-D4.15: write masks use the NV2A order, x = 8 .. w = 1 (xshader.h Instruction).
    writes_diffuse_alpha_ = false;
    for (const xshader::Instruction& instruction : program_.code)
        if (instruction.output == xshader::Output::D0 && (instruction.output_mask & 1) != 0) writes_diffuse_alpha_ = true;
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
    : shader_(std::move(shader)), lowering_(lowering), owned_rows_(std::move(constants)),
      rows_(owned_rows_.data()), row_count_(owned_rows_.size()),
      width_(width), height_(height), depth_scale_(depth_scale), constant_generation_(constant_generation) {
    note_rows();
}
void VertexDrawData::note_rows() {
    rows_bounded_ = rows_bounded(constants());
}
void VertexDrawData::note_rows(uint32_t largest_magnitude) {
    rows_bounded_ = word_bounded(largest_magnitude);
}
uint32_t gather_constant_rows(const float (&constants)[192][4], const uint8_t* slots, size_t count,
                              std::array<float, 4>* out) {
    uint32_t largest = 0;
#if JSRF_VERTEX_PAYLOAD_NEON
    // How many rows ahead the destination's lines are hinted: a 32-byte line holds two rows, and eight rows is four lines
    // in flight, what the Cortex-A9's line-fill buffers take.
    constexpr size_t kHintRowsAhead = 8;
    const uint32x4_t magnitude = vdupq_n_u32(0x7FFFFFFFu);
    uint32x4_t largest_rows = vdupq_n_u32(0);
    // The first lines before the first load: the loop below hints from row kHintRowsAhead on.
    for (size_t i = 0; i < kHintRowsAhead && i < count; i += 2) __builtin_prefetch(out + i, 1);
    for (size_t i = 0; i < count; ++i) {
        if (i + kHintRowsAhead < count && (i & 1) == 0) __builtin_prefetch(out + i + kHintRowsAhead, 1);
        const uint32x4_t row = vreinterpretq_u32_f32(vld1q_f32(constants[slots[i]]));
        vst1q_f32(out[i].data(), vreinterpretq_f32_u32(row));
        largest_rows = vmaxq_u32(largest_rows, vandq_u32(row, magnitude));
    }
    uint32x2_t reduced = vmax_u32(vget_low_u32(largest_rows), vget_high_u32(largest_rows));
    reduced = vpmax_u32(reduced, reduced);
    largest = vget_lane_u32(reduced, 0);
#else
    for (size_t i = 0; i < count; ++i) {
        uint32_t bits[4];
        std::memcpy(bits, constants[slots[i]], sizeof bits);
        std::memcpy(out[i].data(), bits, sizeof bits);
        for (const uint32_t word : bits) {
            const uint32_t cleared = word & 0x7FFFFFFFu;
            largest = cleared > largest ? cleared : largest;
        }
    }
#endif
    return largest;
}
VertexDrawData::VertexDrawData(std::shared_ptr<const VertexProgramSnapshot> shader, const std::array<float, 4>* rows,
    size_t row_count, float width, float height, float depth_scale, const xshader::VertexGlsl* lowering,
    uint64_t constant_generation)
    : shader_(std::move(shader)), lowering_(lowering), rows_(rows), row_count_(row_count),
      width_(width), height_(height), depth_scale_(depth_scale), constant_generation_(constant_generation) {}
bool VertexDrawData::valid_target(float width, float height, float depth_scale) {
    return std::isfinite(width) && std::isfinite(height) && std::isfinite(depth_scale) && width > 0 && height > 0 &&
           depth_scale > 0;
}
bool VertexDrawData::constants_supported() const {
    for (const auto& constant : constants())
        if (!VertexConstantRegisters::row_supported(constant.data())) return false;
    return true;
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4], float width, float height, float depth_scale, std::string& reason,
    bool attributes_bounded, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason,attributes_bounded,false,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create(std::shared_ptr<const VertexProgramSnapshot> shader,
    const VertexConstantRegisters& constants,float width,float height,float depth_scale,std::string& reason,
    bool attributes_bounded, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason,attributes_bounded,false,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_deferred(
    std::shared_ptr<const VertexProgramSnapshot> shader, const float (&constants)[192][4], float width, float height,
    float depth_scale, std::string& reason, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants,width,height,depth_scale,reason,false,true,constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_deferred(
    std::shared_ptr<const VertexProgramSnapshot> shader, const VertexConstantRegisters& constants, float width,
    float height, float depth_scale, std::string& reason, uint64_t constant_generation) {
    return create_owned(std::move(shader),constants.values(),width,height,depth_scale,reason,false,true,
                        constant_generation);
}
std::shared_ptr<const VertexDrawData> VertexDrawData::create_owned(std::shared_ptr<const VertexProgramSnapshot> shader,
    const float (&constants)[192][4],
    float width,float height,float depth_scale,std::string& reason,bool attributes_bounded,bool deferred,
    uint64_t constant_generation) {
    reason.clear();
    if (!shader) { reason = "vertex snapshot has no program"; return {}; }
    if (!valid_target(width, height, depth_scale)) {
        reason = "vertex snapshot has invalid target dimensions";
        return {};
    }
    // GPU-only design (2026-10-14): own every bound bit without numeric
    // classification. Only explicit reference diagnostics inspect ranges.
    // Selecting the bounded program is the one exception: its exactness needs
    // every bound constant within xshader::vertex_value_bounded, and every
    // attribute lane the draw reads (the caller's verdict, or resolve_lowering).
    std::vector<std::array<float, 4>> values(shader->lowered().constants.size());
    for (size_t i = 0; i < values.size(); ++i)
        std::memcpy(values[i].data(), constants[shader->lowered().constants[i]], sizeof(float) * 4);
    const xshader::VertexGlsl* lowering = &shader->lowered();
    if (deferred) {
        if (shader->bounded_lowering()) lowering = nullptr;   // the consumer decides
    } else if (attributes_bounded && shader->bounded_lowering() && rows_bounded(values)) {
        lowering = shader->bounded_lowering();
    }
    return std::shared_ptr<const VertexDrawData>(new VertexDrawData(std::move(shader), std::move(values),
        width,height,depth_scale,lowering,constant_generation));
}
const xshader::VertexGlsl& VertexDrawData::decide_lowering(bool bounded) const {
    const xshader::VertexGlsl* decided = bounded ? shader_->bounded_lowering() : &shader_->lowered();
    lowering_.store(decided, std::memory_order_release);
    return *decided;
}
const xshader::VertexGlsl& VertexDrawData::resolve_lowering(const uint8_t* vertices, size_t vertex_count,
                                                            const VertexLayout& layout) const {
    if (const auto* decided = lowering_.load(std::memory_order_acquire)) return *decided;
    // Cheapest first: the constants' verdict was taken when the draw was made; the vertex bytes are scanned only if
    // it passed.
    return decide_lowering(rows_bounded_ && VertexBoundsScan(layout).bounded(vertices, vertex_count));
}
const xshader::VertexGlsl& VertexDrawData::resolve_lowering_proved(bool vertices_bounded) const {
    if (const auto* decided = lowering_.load(std::memory_order_acquire)) return *decided;
    // The caller's verdict covers the vertex bytes; the constants' was taken when the draw was made (note_rows).
    return decide_lowering(vertices_bounded && rows_bounded_);
}
} // namespace rhi
