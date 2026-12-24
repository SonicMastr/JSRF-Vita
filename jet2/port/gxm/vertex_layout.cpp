#include "vertex_layout.h"

#include <cstring>

namespace jet2gxm {
namespace {

// Whether FetchAttribute gives w = 1 for every vertex of the type, whatever its data: not a colour (w is its alpha),
// not 0x72 (w is its third float), and not four components of the kinds that read them (1 and 5 shorts, 2 floats,
// 4 bytes). The packed normal (6) and the kinds it knows nothing of write 1.
bool w_is_one(uint8_t type) {
    const unsigned kind = type & 15, components = type >> 4;
    if (kind == 0 || type == 0x72) return false;
    const bool reads_four = (kind == 1 || kind == 2 || kind == 4 || kind == 5) && components >= 4;
    return !reads_four;
}

bool same_elements(const VertexLayout& a, const VertexLayout& b) {
    if (a.mask != b.mask) return false;
    for (unsigned n = 0; n < kVertexAttributes; ++n)
        if (a.element[n].format != b.element[n].format || a.element[n].components != b.element[n].components)
            return false;
    return true;
}

}  // namespace

VertexElement stored_as(uint8_t type) {
    switch (type) {
        case 0x12: return {AttributeFormat::kF32, 1, 0};
        case 0x22: return {AttributeFormat::kF32, 2, 0};
        case 0x32: return {AttributeFormat::kF32, 3, 0};
        case 0x42: return {AttributeFormat::kF32, 4, 0};
        case 0x40:   // D3DCOLOR
        case 0x44:   // four bytes, normalised
            return {AttributeFormat::kU8N, 4, 0};
        default: return {AttributeFormat::kF32, static_cast<uint8_t>(w_is_one(type) ? 3 : 4), 0};
    }
}

const VertexLayout* VertexLayouts::intern(uint16_t mask, const uint8_t* types) {
    VertexLayout made;
    made.mask = mask;
    uint32_t stride = 0, attributes = 0;
    bool float4s = true;
    for (unsigned n = 0; n < kVertexAttributes; ++n) {
        if (!(mask >> n & 1)) continue;
        VertexElement element = stored_as(types[n]);
        element.offset = static_cast<uint16_t>(stride);
        stride += element.bytes();
        ++attributes;
        float4s = float4s && element.format == AttributeFormat::kF32 && element.components == 4;
        made.element[n] = element;
    }
    if (float4s) return nullptr;   // also a mask of no attributes
    made.stride = static_cast<uint16_t>(stride);
    made.source_stride = static_cast<uint16_t>(attributes * kFloat4Bytes);
    for (const std::unique_ptr<VertexLayout>& layout : layouts_)
        if (same_elements(*layout, made)) return layout.get();
    if (layouts_.size() >= capacity_) return nullptr;
    made.id = static_cast<uint16_t>(kFirstPackedLayoutId + layouts_.size());
    layouts_.push_back(std::make_unique<VertexLayout>(made));
    return layouts_.back().get();
}

uint32_t pack_runs(const VertexLayout& layout, PackRun (&runs)[kVertexAttributes]) {
    uint32_t count = 0;
    for (unsigned n = 0; n < kVertexAttributes; ++n) {
        if (!(layout.mask >> n & 1)) continue;
        const VertexElement& element = layout.element[n];
        const uint8_t form = element.format == AttributeFormat::kU8N ? kColourForm : element.components;
        runs[count] = {static_cast<uint16_t>(4 * count), element.offset, form};
        ++count;
    }
    return count;
}

namespace portable {
namespace {

// The byte of a colour channel: value * 255 + 0.5, truncated, and held in 0 to 255 (NaN gives 0), as the NEON form's
// conversion and saturating narrows give it.
uint8_t colour_byte(float value) {
    const float scaled = value * 255.0f + 0.5f;
    if (!(scaled > 0.0f)) return 0;
    return scaled >= 255.0f ? 255 : static_cast<uint8_t>(scaled);
}

}  // namespace

void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst) {
    PackRun runs[kVertexAttributes];
    const uint32_t attributes = pack_runs(layout, runs);
    const uint32_t floats = layout.source_stride / 4u;
    for (uint32_t vertex = 0; vertex < count; ++vertex, vertices += floats, dst += layout.stride) {
        for (uint32_t i = 0; i < attributes; ++i) {
            const float* from = vertices + runs[i].from;
            uint8_t* to = dst + runs[i].to;
            if (runs[i].form == kColourForm) {
                for (unsigned k = 0; k < 4; ++k) to[k] = colour_byte(from[k]);
            } else {
                for (unsigned k = 0; k < runs[i].form; ++k) std::memcpy(to + 4 * k, from + k, 4);
            }
        }
    }
}

}  // namespace portable

void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst) {
#if defined(__ARM_NEON)
    neon::pack_vertices(layout, vertices, count, dst);
#else
    portable::pack_vertices(layout, vertices, count, dst);
#endif
}

}  // namespace jet2gxm
