#include "fixed_vertices.h"
#include <rhi/vertex_payload.h>

namespace rhi::gxm {
namespace {
size_t attribute_bytes(AttribType type) {
    switch (type) {
    case AttribType::Float1: case AttribType::UByte4Norm: return 4;
    case AttribType::Float2: return 8;
    case AttribType::Float3: return 12;
    case AttribType::Float4: return 16;
    }
    return 0;
}
}
FixedVertexDefaults fixed_vertex_defaults() {
    FixedVertexDefaults values{};
    values[unsigned(AttribSlot::Position)][3]=1;
    values[unsigned(AttribSlot::Diffuse)]={1,1,1,1};
    for (unsigned slot=unsigned(AttribSlot::Tex0);slot<=unsigned(AttribSlot::Tex3);++slot)
        values[slot][3]=1;
    values[unsigned(AttribSlot::PointSize)][0]=1;
    return values;
}
bool fixed_vertex_binding_plan(const VertexLayout& layout, VertexBindingPlan& out, std::string& reason) {
    out={}; reason.clear();
    if (!layout.stride || layout.count>8) { reason="GXM invalid fixed vertex layout"; return false; }
    VertexBindingPlan plan; plan.stride=layout.stride; plan.count=9;
    for (unsigned slot=0;slot<plan.count;++slot)
        plan.attributes[slot]={uint8_t(slot),1,AttribType::Float4,uint16_t(kFixedDefaultsOffset+16*slot)};
    uint16_t used=0;
    for (unsigned i=0;i<layout.count;++i) {
        const auto& attribute=layout.attributes[i]; const auto slot=unsigned(attribute.slot);
        if (slot>=plan.count || (used&(1u<<slot)) ||
            unsigned(attribute.type)>unsigned(AttribType::UByte4Norm) ||
            size_t(attribute.offset)+attribute_bytes(attribute.type)>layout.stride ||
            (slot==unsigned(AttribSlot::PointSize) && attribute.type!=AttribType::Float1)) {
            reason="GXM invalid fixed vertex attribute"; return false;
        }
        used|=uint16_t(1u<<slot);
        plan.attributes[slot]={uint8_t(slot),0,attribute.type,attribute.offset};
    }
    out=plan; return true;
}
} // namespace rhi::gxm
