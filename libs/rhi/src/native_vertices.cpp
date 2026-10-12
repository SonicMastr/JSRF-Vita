#include "rhi/native_vertices.h"
#include "rhi/vertex_payload.h"
#include "native_vertex_packing.h"
#include <xshader/vertex_output.h>
#include <xshader/vertex_domain.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <iterator>
#if defined(__ARM_NEON)
#include <arm_neon.h>
#endif
namespace rhi {
struct NativeVertexScratch {
    xshader::BatchWorkspace batch;
    std::array<xshader::VertexIn, xshader::kBatchLanes> inputs;
    std::array<xshader::VertexOut, xshader::kBatchLanes> outputs;
    float constants[192][4]{};
};
NativeVertexFallback::NativeVertexFallback() = default;
NativeVertexFallback::~NativeVertexFallback() = default;
namespace {
uint32_t components(AttribType type) {
    switch (type) {
    case AttribType::Float1: return 1;
    case AttribType::Float2: return 2;
    case AttribType::Float3: return 3;
    case AttribType::Float4: case AttribType::UByte4Norm: return 4;
    }
    return 0;
}
bool range_inside(const FrameList& source, ArenaRange range) {
    return uint64_t(range.offset) + range.size <= source.arena().size();
}
#if defined(__ARM_NEON)
bool supported_vector(uint32x4_t bits) {
    // M16 binding domain: classify before floating-point comparisons, because
    // Vita FPSCR.FZ can otherwise hide subnormal inputs. Signed zero is valid.
    const auto magnitude=vandq_u32(bits,vdupq_n_u32(0x7FFFFFFFu));
    // Unsigned subtraction wraps words below the smallest normal above the
    // accepted span; zero is admitted separately. This retains both endpoints
    // of the scalar [0x00800000,0x5E800000] interval with fewer vector compares.
    const auto normal=vcleq_u32(vsubq_u32(magnitude,vdupq_n_u32(0x00800000u)),
                               vdupq_n_u32(0x5E000000u));
    const auto valid=vorrq_u32(normal,vceqq_u32(magnitude,vdupq_n_u32(0)));
    const auto pair=vand_u32(vget_low_u32(valid),vget_high_u32(valid));
    return (vget_lane_u32(pair,0)&vget_lane_u32(pair,1))==UINT32_MAX;
}
template<unsigned Lanes>
uint32x4_t float_attribute_bits(const uint8_t* raw) {
    static_assert(Lanes>=1 && Lanes<=4);
    // Exact-sized memcpy handles unaligned declarations and never reads past
    // a FLOATn attribute. Missing lanes use declared padding (M3b facts §4).
    uint32x4_t bits;
    if constexpr(Lanes==4) std::memcpy(&bits,raw,16);
    else {
        uint32_t padded[4]={0,0,0,0x3F800000u};
        std::memcpy(padded,raw,Lanes*4);
        bits=vld1q_u32(padded);
    }
    return bits;
}
template<unsigned Lanes>
bool float_attribute_supported(const uint8_t* base,size_t stride,size_t count) {
    for(size_t vertex=0;vertex<count;++vertex)
        if(!supported_vector(float_attribute_bits<Lanes>(base+vertex*stride))) return false;
    return true;
}
bool float_attribute_supported(const uint8_t* base,size_t stride,size_t count,unsigned lanes) {
    switch(lanes) {
    case 1:return float_attribute_supported<1>(base,stride,count);
    case 2:return float_attribute_supported<2>(base,stride,count);
    case 3:return float_attribute_supported<3>(base,stride,count);
    case 4:return float_attribute_supported<4>(base,stride,count);
    }
    return false;
}
// Only called after supported_vector admits normal values or signed zero.
// ARM32 GCC scalarizes the intrinsic under strict FP; explicit VCLT keeps the
// four comparisons parallel without changing flags or admitting denormals.
// M16 native-workers note: hardware FZ/tie checks and actual binding pixels.
inline uint32x4_t strict_less(float32x4_t a, float32x4_t b) {
#if defined(__arm__)
    uint32x4_t mask;
    asm("vclt.f32 %q0, %q1, %q2" : "=w"(mask) : "w"(a), "w"(b));
    return mask;
#else
    return vcltq_f32(a,b);
#endif
}

template<unsigned Lanes>
bool float_attribute_bounds(const uint8_t* base,size_t stride,size_t count,
                            xshader::VertexRange4& range) {
    float32x4_t lower=vdupq_n_f32(0),upper=lower;
    for(size_t vertex=0;vertex<count;++vertex) {
        const auto bits=float_attribute_bits<Lanes>(base+vertex*stride);
        if(!supported_vector(bits)) return false;
        const auto values=vreinterpretq_f32_u32(bits);
        if(vertex==0) lower=upper=values;
        else {
            // Strict comparisons retain the first value on ties, exactly like
            // std::min/max, including the sign of zero. VMIN/VMAX have different
            // zero tie behavior, so use compare/select instead (ARM NEON).
            lower=vbslq_f32(strict_less(values,lower),values,lower);
            upper=vbslq_f32(strict_less(upper,values),values,upper);
        }
    }
    float lo[4],hi[4];vst1q_f32(lo,lower);vst1q_f32(hi,upper);
    for(unsigned lane=0;lane<4;++lane) range[lane]={lo[lane],hi[lane]};
    return true;
}
bool float_attribute_bounds(const uint8_t* base,size_t stride,size_t count,unsigned lanes,
                            std::array<xshader::VertexRange,4>& range) {
    // Dispatch once per declaration/group; the inner loop has a fixed load
    // size, integer classification and four parallel bounds comparisons.
    switch(lanes) {
    case 1:return float_attribute_bounds<1>(base,stride,count,range);
    case 2:return float_attribute_bounds<2>(base,stride,count,range);
    case 3:return float_attribute_bounds<3>(base,stride,count,range);
    case 4:return float_attribute_bounds<4>(base,stride,count,range);
    }
    return false;
}
#endif
void packed_attribute_bounds(const uint8_t* base,size_t stride,size_t count,
                             xshader::VertexRange4& range) {
    // UBYTE4 normalization is monotone (M3b declaration facts §4). Collect
    // byte extrema first, then normalize just eight endpoints per group.
    // The resulting float endpoints match the original per-vertex divisions.
    uint8_t lo[8]={255,255,255,255},hi[8]{};
#if defined(__ARM_NEON)
    auto lower=vdup_n_u8(255),upper=vdup_n_u8(0);
    for(size_t vertex=0;vertex<count;++vertex) {
        uint8x8_t values=vdup_n_u8(0);
        std::memcpy(&values,base+vertex*stride,4);
        lower=vmin_u8(lower,values);upper=vmax_u8(upper,values);
    }
    vst1_u8(lo,lower);vst1_u8(hi,upper);
#else
    for(size_t vertex=0;vertex<count;++vertex) {
        const auto* raw=base+vertex*stride;
        for(unsigned lane=0;lane<4;++lane) {
            lo[lane]=std::min(lo[lane],raw[lane]);
            hi[lane]=std::max(hi[lane],raw[lane]);
        }
    }
#endif
    for(unsigned lane=0;lane<4;++lane)range[lane]={float(lo[lane])/255.0f,float(hi[lane])/255.0f};
}
VertexLayout fallback_layout() {
    VertexLayout result;
    result.stride = sizeof(xshader::VertexOut); result.count = 7;
    result.attributes[0] = {AttribSlot::Position, AttribType::Float4, offsetof(xshader::VertexOut, pos)};
    result.attributes[1] = {AttribSlot::Diffuse, AttribType::Float4, offsetof(xshader::VertexOut, d0)};
    result.attributes[2] = {AttribSlot::Specular, AttribType::Float4, offsetof(xshader::VertexOut, d1)};
    for (size_t stage = 0; stage < 4; ++stage)
        result.attributes[3 + stage] = {AttribSlot(unsigned(AttribSlot::Tex0) + unsigned(stage)), AttribType::Float4,
            uint16_t(offsetof(xshader::VertexOut, t) + stage * sizeof(float) * 4)};
    return result;
}
VertexLayout packed_layout(NativeVertexPacking packing, bool points) {
    auto result = fallback_layout();
    if (packing == NativeVertexPacking::Combiner) {
        // The GXM combiner consumes the seven float4 outputs, not VertexOut's
        // trailing CPU fog scalar (M16 diagnostic combiner layout).
        result.stride = offsetof(xshader::VertexOut, fog);
    } else if (packing != NativeVertexPacking::Complete) {
        result.count = packing == NativeVertexPacking::Textured ? 3 : 2;
        result.stride = uint16_t(result.count * 16);
        result.attributes[2] = {AttribSlot::Tex0, AttribType::Float4, 32};
        for (size_t i = result.count; i < std::size(result.attributes); ++i) result.attributes[i] = {};
    }
    if (points) {
        result.attributes[result.count++] = {AttribSlot::PointSize, AttribType::Float1, result.stride};
        result.stride += 4;
    }
    return result;
}
bool lower_native_vertex_draw_impl(const FrameList& source, const DrawCall& draw,
    NativeVertexFallback& out, FrameList& storage, DrawCall& result,
    NativeVertexPacking packing, bool packed_points, std::string& reason) {
    reason.clear();
    out.point_sizes.clear();
    if (&source == &storage || &source == &out.storage) {
        reason = "CPU vertex fallback source aliases its destination"; return false;
    }
    out.storage.reset(); out.draw = {}; storage.reset(); result = {};
    if (draw.program.vertex != VertexMode::Nv2a || !draw.vertex_data) {
        reason = "CPU vertex fallback requires an owned NV2A draw"; return false;
    }
    const auto& data = *draw.vertex_data;
    const auto& shader = data.shader();
    if (draw.layout.stride == 0 || draw.layout.count > 8 ||
        draw.layout.count != shader.lowered().inputs.size() ||
        data.constants().size() != shader.lowered().constants.size() ||
        !range_inside(source, draw.vertices) || !range_inside(source, draw.indices)) {
        reason = "invalid owned NV2A input ranges"; return false;
    }
    for (size_t attribute = 0; attribute < draw.layout.count; ++attribute) {
        const auto& from = draw.layout.attributes[attribute];
        const auto count = components(from.type);
        const auto size = from.type == AttribType::UByte4Norm ? 4 : count * 4;
        if (unsigned(from.slot) != attribute || count == 0 || uint32_t(from.offset) + size > draw.layout.stride) {
            reason = "invalid owned NV2A input layout"; return false;
        }
    }
    const size_t vertex_count = draw.vertices.size / draw.layout.stride;
    const auto layout = packed_layout(packing, packed_points);
    if (vertex_count > std::numeric_limits<uint32_t>::max() / layout.stride) {
        reason = "CPU vertex fallback output exceeds frame range"; return false;
    }
    if (!out.scratch) out.scratch = std::make_unique<NativeVertexScratch>();
    auto& scratch = *out.scratch;
    std::memset(scratch.constants, 0, sizeof scratch.constants);
    for (size_t i = 0; i < data.constants().size(); ++i)
        std::memcpy(scratch.constants[shader.lowered().constants[i]], data.constants()[i].data(), sizeof(float) * 4);
    result = draw; result.vertex_data.reset();
    result.program.vertex = VertexMode::PreTransformed; result.program.lighting = false;
    result.program.tex_source[0] = TexSource::UV0; result.program.tex_source[1] = TexSource::UV1;
    result.program.tex_matrix[0] = false; result.program.tex_matrix[1] = false;
    result.layout = layout;
    result.vertices = storage.allocate(vertex_count * layout.stride);
    const bool points = draw.prim == Prim::PointList;
    if (points) out.point_sizes.resize(vertex_count);
    result.viewport = {0, 0, data.width(), data.height(), 0, 1};
    // Every batch has the same declaration and kernels read inputs as const.
    // Clear undeclared registers and establish FLOATn padding once per draw,
    // then overwrite only actual attribute components for each vertex. Reset
    // again on the next draw so shader/declaration changes cannot retain data.
    const auto active = std::min(vertex_count, xshader::kBatchLanes);
    std::fill_n(scratch.inputs.begin(), active, xshader::VertexIn{});
    for (size_t vertex = 0; vertex < active; ++vertex)
        for (size_t i = 0; i < draw.layout.count; ++i)
            scratch.inputs[vertex].v[shader.lowered().inputs[i]][3] = 1.0f;
    for (size_t first = 0; first < vertex_count; first += xshader::kBatchLanes) {
        const size_t count = std::min(vertex_count - first, xshader::kBatchLanes);
        for (size_t vertex = 0; vertex < count; ++vertex) {
            const uint8_t* raw = source.arena().data() + draw.vertices.offset + (first + vertex) * draw.layout.stride;
            for (size_t i = 0; i < draw.layout.count; ++i) {
                const auto& attribute = draw.layout.attributes[i];
                auto& input = scratch.inputs[vertex].v[shader.lowered().inputs[i]];
                if (attribute.type == AttribType::UByte4Norm) {
                    for (size_t lane = 0; lane < 4; ++lane) input[lane] = float(raw[attribute.offset + lane]) / 255.0f;
                } else std::memcpy(input, raw + attribute.offset, components(attribute.type) * sizeof(float));
            }
        }
        const char* unsupported = nullptr;
        bool executed = true;
        if (points) {
            // The existing AOT ABI returns only VertexOut. Execute the whole
            // point vertex once with the batch interpreter rather than run
            // a second shader pass just to recover oPts (M16 point contract).
            executed = xshader::run_batch_with_point_sizes(shader.prepared(), scratch.constants,
                scratch.inputs.data(), count, scratch.outputs.data(), out.point_sizes.data() + first,
                scratch.batch, &unsupported);
        } else if (const auto kernel = shader.native_kernel())
            kernel(scratch.constants,scratch.inputs.data(),count,scratch.outputs.data());
        else executed = xshader::run_batch(shader.prepared(), scratch.constants, scratch.inputs.data(), count,
                                           scratch.outputs.data(), scratch.batch, &unsupported);
        if (!executed) {
            reason = std::string("unsupported owned vertex program: ") + (unsupported ? unsupported : "unknown");
            storage.reset(); result = {}; out.point_sizes.clear(); return false;
        }
        for (size_t vertex = 0; vertex < count; ++vertex) {
            auto& output = scratch.outputs[vertex];
            float clip[4];
            xshader::window_to_clip(output.pos, data.width(), data.height(), data.depth_scale(), clip);
            std::memcpy(output.pos, clip, sizeof clip);
            for (size_t stage = 0; stage < 4; ++stage) {
                output.t[stage][0] *= draw.vertex_texture_scale[stage][0];
                output.t[stage][1] *= draw.vertex_texture_scale[stage][1];
            }
            if (packing != NativeVertexPacking::Complete || packed_points) {
                // Pack directly from the batch result: no full VertexOut
                // write/read cycle through a second frame arena (M16).
                auto* to = storage.arena_bytes(result.vertices) + (first + vertex) * layout.stride;
                const auto bytes = packing == NativeVertexPacking::Complete ? sizeof output :
                    (packing == NativeVertexPacking::Combiner ? offsetof(xshader::VertexOut, fog) : 32);
                std::memcpy(to, &output, bytes);
                if (packing == NativeVertexPacking::Textured) std::memcpy(to + 32, output.t[0], 16);
                if (packed_points) {
                    const auto size = out.point_sizes[first + vertex];
                    uint32_t bits; std::memcpy(&bits, &size, 4);
                    const auto magnitude = bits & 0x7FFFFFFFu;
                    if (magnitude >= 0x7F800000u || ((bits >> 31) && magnitude)) {
                        reason = "GXM point size must be finite and nonnegative";
                        storage.reset(); result = {}; out.point_sizes.clear(); return false;
                    }
                    std::memcpy(to + layout.stride - 4, &size, 4);
                }
            }
        }
        if (packing == NativeVertexPacking::Complete && !packed_points)
            std::memcpy(storage.arena_bytes(result.vertices) + first * sizeof(xshader::VertexOut),
                        scratch.outputs.data(), count * sizeof(xshader::VertexOut));
    }
    // Appending indices can relocate the destination arena, after output
    // pointers have expired. Keep original indices and first/count.
    if (draw.indices.size) result.indices = storage.append(source.arena().data() + draw.indices.offset, draw.indices.size);
    return true;
}
}
bool lower_native_vertex_draw(const FrameList& source, const DrawCall& draw,
                              NativeVertexFallback& out, std::string& reason) {
    return lower_native_vertex_draw_impl(source, draw, out, out.storage, out.draw,
        NativeVertexPacking::Complete, false, reason);
}
bool lower_native_vertex_draw_packed(const FrameList& source, const DrawCall& draw,
    NativeVertexFallback& scratch, FrameList& destination, DrawCall& output,
    NativeVertexPacking packing, std::string& reason) {
    return lower_native_vertex_draw_impl(source, draw, scratch, destination, output,
        packing, draw.prim == Prim::PointList, reason);
}
bool native_vertex_bindings_supported(const FrameList& frame, const DrawCall& draw, std::string& reason) {
    return native_vertex_bindings_supported(frame,draw,reason,xshader::VertexDomainOptions{});
}
bool native_vertex_bindings_supported(const FrameList& frame, const DrawCall& draw, std::string& reason,
                                     const xshader::VertexDomainOptions& options) {
    reason.clear();
    if (!draw.vertex_data || draw.layout.stride == 0 || draw.layout.count > 8 || !range_inside(frame, draw.vertices) ||
        draw.vertices.size % draw.layout.stride != 0) {
        reason = "invalid owned GPU vertex input"; return false;
    }
    const auto& shader = draw.vertex_data->shader();
    if (draw.layout.count != shader.lowered().inputs.size() ||
        draw.vertex_data->constants().size() != shader.lowered().constants.size()) {
        reason = "invalid owned GPU vertex bindings"; return false;
    }
    // Classify bits: Vita FPSCR.FZ can turn a denormal comparison into zero
    // (M16 device probe). Match xshader's preliminary 2^62 binding bound.
#if !defined(__ARM_NEON)
    const auto supported = [](const void* value) {
        uint32_t bits;
        std::memcpy(&bits, value, sizeof bits);
        bits &= 0x7FFFFFFFu;
        return (bits == 0 || bits >= 0x00800000u) && bits <= 0x5E800000u;
    };
#endif
    const bool points = draw.prim == Prim::PointList;
    auto domain = options;
    domain.require_nonnegative_point_size = points;
    // Finite MOV/MUL bindings alone do not prove a nonnegative final oPts.x.
    // Points use the same grouped range scan, without CPU vertex execution.
    const bool binding_only = shader.binding_bounds_sufficient() && !points;
    for (size_t binding = 0; binding < draw.vertex_data->constants().size(); ++binding) {
        const auto& constant = draw.vertex_data->constants()[binding];
#if defined(__ARM_NEON)
        uint32x4_t bits;std::memcpy(&bits,constant.data(),16);
        if(!supported_vector(bits)) {reason="exceptional vertex constant requires CPU fallback";return false;}
#else
        for (size_t lane = 0; lane < 4; ++lane) {
            const auto& value = constant[lane];
            if (!supported(&value)) { reason = "exceptional vertex constant requires CPU fallback"; return false; }
        }
#endif
    }
    for (size_t i = 0; i < draw.layout.count; ++i) {
        const auto& attribute = draw.layout.attributes[i];
        const auto lanes = components(attribute.type);
        const auto bytes = attribute.type == AttribType::UByte4Norm ? 4 : lanes * 4;
        if (lanes == 0 || unsigned(attribute.slot) != i || uint32_t(attribute.offset) + bytes > draw.layout.stride) {
            reason = "invalid owned GPU vertex layout"; return false;
        }
        if (binding_only && attribute.type != AttribType::UByte4Norm) {
#if defined(__ARM_NEON)
            const auto* base=frame.arena().data()+draw.vertices.offset+attribute.offset;
            if(!float_attribute_supported(base,draw.layout.stride,draw.vertices.size/draw.layout.stride,lanes)) {
                reason="exceptional vertex input requires CPU fallback";return false;
            }
#else
            for (size_t vertex = 0; vertex < draw.vertices.size / draw.layout.stride; ++vertex) {
                const auto* raw = frame.arena().data()+draw.vertices.offset+vertex*draw.layout.stride+attribute.offset;
                for (size_t lane = 0; lane < lanes; ++lane)
                    if (!supported(raw+lane*4)) { reason = "exceptional vertex input requires CPU fallback"; return false; }
            }
#endif
        }
    }
    if (binding_only) return true;
    // MOV/MUL-only admission above needs no interval registers. Build the
    // 6 KiB constant range table only for programs that propagate intervals;
    // unbound registers still start at zero for relative reads (M16 domain).
    xshader::VertexConstantRanges constants{};
    for (size_t binding = 0; binding < draw.vertex_data->constants().size(); ++binding) {
        const auto& constant = draw.vertex_data->constants()[binding];
        for (size_t lane = 0; lane < 4; ++lane)
            constants[shader.lowered().constants[binding]][lane] = {constant[lane],constant[lane]};
    }
    // Collect bounds during the required bit scan, then propagate once per
    // group. No per-vertex CPU shader run or widened/copied vertex stream.
    // A small group reduces false rejections from unrelated vertex values.
    constexpr size_t kDomainGroup = 128;
    const size_t count = draw.vertices.size / draw.layout.stride;
    for (size_t first = 0; first < count; first += kDomainGroup) {
        xshader::VertexInputRanges inputs{};
        const auto end = std::min(count,first+kDomainGroup);
        // Each declaration keeps its type, offset and input register throughout
        // the group. Hoist that work out of the per-vertex scan while preserving
        // each lane's original vertex order, including signed-zero ties.
        for (size_t binding = 0; binding < draw.layout.count; ++binding) {
            const auto& attribute = draw.layout.attributes[binding];
            const auto lanes = components(attribute.type);
            auto& range = inputs[shader.lowered().inputs[binding]];
            const auto* base=frame.arena().data()+draw.vertices.offset+
                first*draw.layout.stride+attribute.offset;
            if(attribute.type==AttribType::UByte4Norm) {
                packed_attribute_bounds(base,draw.layout.stride,end-first,range);
                continue;
            }
#if defined(__ARM_NEON)
            if (!float_attribute_bounds(base,draw.layout.stride,end-first,lanes,range)) {
                reason = "exceptional vertex input requires CPU fallback"; return false;
            }
            continue;
#else
            for (size_t vertex = first; vertex < end; ++vertex) {
                const auto* raw = frame.arena().data() + draw.vertices.offset +
                    vertex * draw.layout.stride + attribute.offset;
                float values[4] = {0,0,0,1}; // FLOATn declaration padding, facts section 4
                std::memcpy(values,raw,lanes*sizeof(float));
                for (size_t lane = 0; lane < lanes; ++lane)
                    if (!supported(values+lane)) {
                        reason = "exceptional vertex input requires CPU fallback"; return false;
                    }
                for (size_t lane = 0; lane < 4; ++lane) {
                    if (vertex == first) range[lane] = {values[lane],values[lane]};
                    else {
                        range[lane].lower = std::min(range[lane].lower,values[lane]);
                        range[lane].upper = std::max(range[lane].upper,values[lane]);
                    }
                }
            }
#endif
        }
        if (!xshader::vertex_intermediates_supported(shader.program(),inputs,constants,reason,domain)) {
            // M16 small-draw coverage: unrelated vertices can make an enclosure
            // contain a zero divisor even when each smaller part is safe. Keep
            // the common scan unchanged; retry only failed draws of 5-32 vertices.
            // Subranges contain at most four vertices, so recursion stops after
            // one level and performs at most eight additional complete proofs.
            if (count <= 4 || count > 32) return false;
            const auto original_reason = reason;
            auto part_draw = draw;
            for (size_t part = first; part < end; part += 4) {
                part_draw.vertices = {draw.vertices.offset + uint32_t(part * draw.layout.stride),
                    uint32_t(std::min(end-part,size_t(4)) * draw.layout.stride)};
                if (!native_vertex_bindings_supported(frame,part_draw,reason,domain)) {
                    reason = original_reason;
                    return false;
                }
            }
        }
    }
    return true;
}
} // namespace rhi
