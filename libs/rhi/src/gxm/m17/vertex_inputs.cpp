#include "gxm/m17/vertex_inputs.h"

#include <algorithm>
#include <cstring>

#include "gxm/m17/fixed_vertex_cg.h"

namespace rhi::gxm::m17 {
namespace {

unsigned component_count(AttribType type) {
    switch (type) {
        case AttribType::Float1: return 1;
        case AttribType::Float2: return 2;
        case AttribType::Float3: return 3;
        case AttribType::Float4: return 4;
        case AttribType::UByte4Norm: return 4;
    }
    return 0;
}

size_t attribute_bytes(AttribType type) {
    return type == AttribType::UByte4Norm ? 4 : 4 * component_count(type);
}

bool known_type(AttribType type) { return unsigned(type) <= unsigned(AttribType::UByte4Norm); }

// One layout attribute as an input read from stream 0.
VertexInput from_layout(uint8_t id, const VertexAttribute& attribute) {
    VertexInput input;
    input.id = id;
    input.stream = 0;
    // A D3DCOLOR is four unsigned normalised bytes; the program swizzles it when its key says so (fixed_vertex_cg.h).
    input.format = attribute.type == AttribType::UByte4Norm ? InputFormat::U8N : InputFormat::F32;
    input.components = uint8_t(component_count(attribute.type));
    input.offset = attribute.offset;
    return input;
}

void put_float4(uint8_t* block, uint32_t offset, float x, float y, float z, float w) {
    const float value[4] = {x, y, z, w};
    std::memcpy(block + offset, value, sizeof value);
}

}  // namespace

void write_constant_block(uint8_t* block) {
    std::memset(block, 0, kConstantBlockBytes);
    // The zero float4 at kZeroInputOffset is already there. The fixed-function defaults follow M17-D9a: position
    // (0,0,0,1), normal 0, diffuse (1,1,1,1), specular 0, UV0-3 (0,0,0,1), point size 1.
    const auto slot_offset = [](AttribSlot slot) { return kFixedDefaultsOffset + 16 * uint32_t(slot); };
    put_float4(block, slot_offset(AttribSlot::Position), 0, 0, 0, 1);
    put_float4(block, slot_offset(AttribSlot::Diffuse), 1, 1, 1, 1);
    for (AttribSlot uv : {AttribSlot::Tex0, AttribSlot::Tex1, AttribSlot::Tex2, AttribSlot::Tex3})
        put_float4(block, slot_offset(uv), 0, 0, 0, 1);
    put_float4(block, slot_offset(AttribSlot::PointSize), 1, 0, 0, 0);
    std::memset(block + kWhiteTexelOffset, 0xFF, 4);
}

unsigned VertexInputs::stream_count() const {
    for (const VertexInput& input : inputs)
        if (input.stream == 1) return 2;
    return 1;
}

std::vector<uint8_t> VertexInputs::encode() const {
    std::vector<uint8_t> bytes;
    bytes.reserve(3 + inputs.size() * 6);
    bytes.push_back(uint8_t(kind));
    bytes.push_back(uint8_t(stride & 0xFF));
    bytes.push_back(uint8_t(stride >> 8));
    for (const VertexInput& input : inputs) {
        bytes.push_back(input.id);
        bytes.push_back(input.stream);
        bytes.push_back(uint8_t(input.format));
        bytes.push_back(input.components);
        bytes.push_back(uint8_t(input.offset & 0xFF));
        bytes.push_back(uint8_t(input.offset >> 8));
    }
    return bytes;
}

bool nv2a_vertex_inputs(const VertexProgramSnapshot& snapshot, const VertexLayout& layout, VertexInputs& out,
                        std::string& reason) {
    out = VertexInputs{};
    reason.clear();
    // The compact layout (M16-D3): attribute i feeds the i-th declared register, and the declaration lists them in
    // ascending register order. A layout that disagrees with its program is a recorder bug.
    const std::vector<uint8_t>& declared = snapshot.lowered().inputs;
    if (!layout.stride || layout.count > 8 || layout.count != declared.size()) {
        reason = "GXM vertex layout disagrees with its program";
        return false;
    }
    for (unsigned i = 0; i < layout.count; ++i) {
        const VertexAttribute& attribute = layout.attributes[i];
        if (unsigned(attribute.slot) != i || !known_type(attribute.type) ||
            size_t(attribute.offset) + attribute_bytes(attribute.type) > layout.stride) {
            reason = "GXM vertex layout disagrees with its program: attribute " + std::to_string(i) +
                     " is not compact or leaves the stride";
            return false;
        }
    }
    VertexInputs inputs;
    inputs.kind = InputKind::Nv2a;
    inputs.stride = layout.stride;
    for (const uint8_t reg : snapshot.used_inputs()) {
        const auto found = std::find(declared.begin(), declared.end(), reg);
        if (found == declared.end()) {
            // A register the program reads and the declaration lacks reads zeros, unlike the typed FLOAT1-3 padding
            // whose w is 1 (SDK graphics guide 4.4; M17-D10).
            inputs.inputs.push_back(VertexInput{reg, 1, InputFormat::F32, 4, uint16_t(kZeroInputOffset)});
        } else {
            inputs.inputs.push_back(from_layout(reg, layout.attributes[size_t(found - declared.begin())]));
        }
    }
    out = std::move(inputs);
    return true;
}

bool fixed_vertex_inputs(const FixedVertexKey& key, const VertexLayout& layout, VertexInputs& out,
                         std::string& reason) {
    out = VertexInputs{};
    reason.clear();
    if (!layout.stride || layout.count > 8) {
        reason = "GXM invalid fixed vertex layout";
        return false;
    }
    const VertexAttribute* supplied[9] = {};
    for (unsigned i = 0; i < layout.count; ++i) {
        const VertexAttribute& attribute = layout.attributes[i];
        const unsigned slot = unsigned(attribute.slot);
        if (slot > unsigned(AttribSlot::PointSize) || supplied[slot] || !known_type(attribute.type) ||
            size_t(attribute.offset) + attribute_bytes(attribute.type) > layout.stride ||
            (attribute.slot == AttribSlot::PointSize && attribute.type != AttribType::Float1)) {
            reason = "GXM invalid fixed vertex attribute";
            return false;
        }
        supplied[slot] = &attribute;
    }
    VertexInputs inputs;
    inputs.kind = InputKind::Fixed;
    inputs.stride = layout.stride;
    // psp2cgc keeps only the attributes the program reads (fixed_vertex_cg.h); binding any other would name a register
    // the program does not have.
    const uint32_t read = fixed_vertex_attributes_read(key);
    for (unsigned slot = 0; slot <= unsigned(AttribSlot::PointSize); ++slot) {
        if ((read & (1u << slot)) == 0) continue;
        if (supplied[slot]) {
            inputs.inputs.push_back(from_layout(uint8_t(slot), *supplied[slot]));
        } else {
            VertexInput input;
            input.id = uint8_t(slot);
            input.stream = 1;
            input.components = slot == unsigned(AttribSlot::PointSize) ? 1 : 4;
            input.offset = uint16_t(kFixedDefaultsOffset + 16 * slot);
            inputs.inputs.push_back(input);
        }
    }
    out = std::move(inputs);
    return true;
}

VertexInputs present_vertex_inputs() {
    VertexInputs inputs;
    inputs.kind = InputKind::Present;
    inputs.stride = uint16_t(kPresentVertexStride);
    inputs.inputs.push_back(VertexInput{0, 0, InputFormat::F32, 4, 0});    // position, clip space (xyzw)
    inputs.inputs.push_back(VertexInput{1, 0, InputFormat::F32, 2, 16});   // back buffer coordinate (u, v)
    return inputs;
}

VertexInputs clear_vertex_inputs() {
    VertexInputs inputs;
    inputs.kind = InputKind::Clear;
    inputs.stride = uint16_t(kClearVertexStride);
    inputs.inputs.push_back(VertexInput{0, 0, InputFormat::F32, 4, 0});    // position, clip space (xyzw)
    inputs.inputs.push_back(VertexInput{1, 0, InputFormat::F32, 4, 16});   // colour (byte / 255 as floats)
    return inputs;
}

std::string input_parameter_name(InputKind kind, uint8_t id) {
    switch (kind) {
        case InputKind::Nv2a: return "nv_input_" + std::to_string(unsigned(id));
        case InputKind::Fixed: {
            // The names fixed_vertex_cg.cpp declares, one per AttribSlot.
            static const char* const names[] = {"in_position", "in_normal", "in_diffuse", "in_specular", "in_uv0",
                                                "in_uv1",      "in_uv2",    "in_uv3",      "in_point_size"};
            return id < 9 ? names[id] : "in_unknown";
        }
        case InputKind::Present: return id == 0 ? "position" : "uv";
        case InputKind::Clear: return id == 0 ? "position" : "colour";
    }
    return {};
}

bool check_point_sizes(const FrameList& frame, std::string& err) {
    for (const DrawCall& draw : frame.draws()) {
        if (draw.program.vertex == VertexMode::Nv2a) continue;
        for (uint8_t i = 0; i < draw.layout.count; ++i) {
            const VertexAttribute& attribute = draw.layout.attributes[i];
            if (attribute.slot != AttribSlot::PointSize) continue;
            if (attribute.type != AttribType::Float1 || draw.prim != Prim::PointList) {
                err = "point size requires a float point-list attribute";
                return false;
            }
            const size_t vertex_count = draw.layout.stride ? draw.vertices.size / draw.layout.stride : 0;
            for (size_t vertex = 0; vertex < vertex_count; ++vertex) {
                uint32_t bits;
                std::memcpy(&bits, frame.arena().data() + draw.vertices.offset + vertex * draw.layout.stride +
                                       attribute.offset, sizeof bits);
                // Finite (exponent not all ones) and not negative; -0 passes.
                const uint32_t magnitude = bits & 0x7FFFFFFFu;
                if (magnitude >= 0x7F800000u || ((bits >> 31) && magnitude)) {
                    err = "point size must be finite and nonnegative";
                    return false;
                }
            }
        }
    }
    return true;
}

}  // namespace rhi::gxm::m17
