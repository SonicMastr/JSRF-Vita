#include "rhi/native_vertices.h"
#include "rhi/vertex_payload.h"
#include <xshader/vertex_output.h>
#include <xshader/vertex_domain.h>
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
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
}
bool lower_native_vertex_draw(const FrameList& source, const DrawCall& draw,
                              NativeVertexFallback& out, std::string& reason) {
    reason.clear();
    out.point_sizes.clear();
    if (&source == &out.storage) { reason = "CPU vertex fallback source aliases its destination"; return false; }
    out.storage.reset(); out.draw = {};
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
    if (vertex_count > std::numeric_limits<uint32_t>::max() / sizeof(xshader::VertexOut)) {
        reason = "CPU vertex fallback output exceeds frame range"; return false;
    }
    if (!out.scratch) out.scratch = std::make_unique<NativeVertexScratch>();
    auto& scratch = *out.scratch;
    std::memset(scratch.constants, 0, sizeof scratch.constants);
    for (size_t i = 0; i < data.constants().size(); ++i)
        std::memcpy(scratch.constants[shader.lowered().constants[i]], data.constants()[i].data(), sizeof(float) * 4);
    out.draw = draw; out.draw.vertex_data.reset();
    out.draw.program.vertex = VertexMode::PreTransformed; out.draw.program.lighting = false;
    out.draw.program.tex_source[0] = TexSource::UV0; out.draw.program.tex_source[1] = TexSource::UV1;
    out.draw.program.tex_matrix[0] = false; out.draw.program.tex_matrix[1] = false;
    out.draw.layout = fallback_layout();
    out.draw.vertices = out.storage.allocate(vertex_count * sizeof(xshader::VertexOut));
    const bool points = draw.prim == Prim::PointList;
    if (points) out.point_sizes.resize(vertex_count);
    out.draw.viewport = {0, 0, data.width(), data.height(), 0, 1};
    for (size_t first = 0; first < vertex_count; first += xshader::kBatchLanes) {
        const size_t count = std::min(vertex_count - first, xshader::kBatchLanes);
        for (size_t vertex = 0; vertex < count; ++vertex) {
            scratch.inputs[vertex] = {}; // no stale undeclared inputs across shader changes
            const uint8_t* raw = source.arena().data() + draw.vertices.offset + (first + vertex) * draw.layout.stride;
            for (size_t i = 0; i < draw.layout.count; ++i) {
                const auto& attribute = draw.layout.attributes[i];
                auto& input = scratch.inputs[vertex].v[shader.lowered().inputs[i]];
                input[3] = 1.0f; // declared FLOATn padding (M3b facts section 4)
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
            out.storage.reset(); out.draw = {}; out.point_sizes.clear(); return false;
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
        }
        std::memcpy(out.storage.arena_bytes(out.draw.vertices) + first * sizeof(xshader::VertexOut),
                    scratch.outputs.data(), count * sizeof(xshader::VertexOut));
    }
    // Appending indices can relocate the destination arena, after output
    // pointers have expired. Keep original indices and first/count.
    if (draw.indices.size) out.draw.indices = out.storage.append(source.arena().data() + draw.indices.offset, draw.indices.size);
    return true;
}
bool native_vertex_bindings_supported(const FrameList& frame, const DrawCall& draw, std::string& reason) {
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
    const auto supported = [](const void* value) {
        uint32_t bits;
        std::memcpy(&bits, value, sizeof bits);
        bits &= 0x7FFFFFFFu;
        return (bits == 0 || bits >= 0x00800000u) && bits <= 0x5E800000u;
    };
    xshader::VertexConstantRanges constants{};
    const bool points = draw.prim == Prim::PointList;
    // Finite MOV/MUL bindings alone do not prove a nonnegative final oPts.x.
    // Points use the same grouped range scan, without CPU vertex execution.
    const bool binding_only = shader.binding_bounds_sufficient() && !points;
    for (size_t binding = 0; binding < draw.vertex_data->constants().size(); ++binding) {
        const auto& constant = draw.vertex_data->constants()[binding];
        for (size_t lane = 0; lane < 4; ++lane) {
            const auto& value = constant[lane];
            if (!supported(&value)) { reason = "exceptional vertex constant requires CPU fallback"; return false; }
            if (!binding_only) constants[shader.lowered().constants[binding]][lane] = {value,value};
        }
    }
    for (size_t i = 0; i < draw.layout.count; ++i) {
        const auto& attribute = draw.layout.attributes[i];
        const auto lanes = components(attribute.type);
        const auto bytes = attribute.type == AttribType::UByte4Norm ? 4 : lanes * 4;
        if (lanes == 0 || unsigned(attribute.slot) != i || uint32_t(attribute.offset) + bytes > draw.layout.stride) {
            reason = "invalid owned GPU vertex layout"; return false;
        }
        if (binding_only && attribute.type != AttribType::UByte4Norm) {
            for (size_t vertex = 0; vertex < draw.vertices.size / draw.layout.stride; ++vertex) {
                const auto* raw = frame.arena().data()+draw.vertices.offset+vertex*draw.layout.stride+attribute.offset;
                for (size_t lane = 0; lane < lanes; ++lane)
                    if (!supported(raw+lane*4)) { reason = "exceptional vertex input requires CPU fallback"; return false; }
            }
        }
    }
    if (binding_only) return true;
    // Collect bounds during the required bit scan, then propagate once per
    // group. No per-vertex CPU shader run or widened/copied vertex stream.
    // A small group reduces false rejections from unrelated vertex values.
    constexpr size_t kDomainGroup = 128;
    const size_t count = draw.vertices.size / draw.layout.stride;
    for (size_t first = 0; first < count; first += kDomainGroup) {
        xshader::VertexInputRanges inputs{};
        const auto end = std::min(count,first+kDomainGroup);
        for (size_t vertex = first; vertex < end; ++vertex) {
            const auto* raw = frame.arena().data() + draw.vertices.offset + vertex * draw.layout.stride;
            for (size_t binding = 0; binding < draw.layout.count; ++binding) {
                const auto& attribute = draw.layout.attributes[binding];
                float values[4] = {0,0,0,1}; // FLOATn declaration padding, facts section 4
                if (attribute.type == AttribType::UByte4Norm) {
                    for (size_t lane = 0; lane < 4; ++lane) values[lane] = float(raw[attribute.offset+lane])/255.0f;
                } else {
                    const auto lanes = components(attribute.type);
                    for (size_t lane = 0; lane < lanes; ++lane)
                        if (!supported(raw+attribute.offset+lane*4)) {
                            reason = "exceptional vertex input requires CPU fallback"; return false;
                        }
                    std::memcpy(values,raw+attribute.offset,lanes*sizeof(float));
                }
                auto& range = inputs[shader.lowered().inputs[binding]];
                for (size_t lane = 0; lane < 4; ++lane) {
                    if (vertex == first) range[lane] = {values[lane],values[lane]};
                    else {
                        range[lane].lower = std::min(range[lane].lower,values[lane]);
                        range[lane].upper = std::max(range[lane].upper,values[lane]);
                    }
                }
            }
        }
        if (!xshader::vertex_intermediates_supported(shader.program(),inputs,constants,reason,points)) return false;
    }
    return true;
}
} // namespace rhi
