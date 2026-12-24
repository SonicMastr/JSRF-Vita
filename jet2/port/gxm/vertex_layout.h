#pragma once
// How kept geometry is stored in GPU memory. The host (Jet2 device.cpp FetchAttribute) makes a float4 of every vertex
// attribute, and streamed draws keep that. A mesh kept on the GPU is stored compactly instead, close to the game's own
// formats: each attribute as 1 to 4 floats or as four normalised bytes. The vertex program is patched for the layout
// (programs.h), so the shaders still read float4s. Pure C++: no libgxm and nothing of Jet2's.
//
// What is stored for each of the game's types (the type byte is n << 4 | kind, as FetchAttribute reads it):
//
//   the game's type                        stored as
//   0x12, 0x22, 0x32, 0x42 (float1 to 4)   1 to 4 floats
//   0x40 (D3DCOLOR), 0x44 (4 bytes)        four bytes r, g, b, a, normalised, in the order FetchAttribute writes
//   any other that always gives w = 1      3 floats (0x16 packed normal; shorts and bytes of up to 3 components;
//                                          types FetchAttribute gives 0, 0, 0, 1)
//   any other                              4 floats
//
// Components past the stored ones must read as 0, 0, 0, 1; with that, every float form is exact. The graphics guide
// (line 827) says the patcher's code supplies them but not with which values; on a Vita the picture is
// that of float4s (2026-12-24, Skyscraper district), so they are these.
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace jet2gxm {

// SceGxmAttributeFormat values (programs_vita.cpp checks them).
enum class AttributeFormat : uint8_t { kU8N = 4, kF32 = 9 };

constexpr unsigned kVertexAttributes = 16;
constexpr uint32_t kFloat4Bytes = 16;

// A layout's id is part of the key of a patched vertex program (programs.cpp). A vertex of float4s alone has its stride
// as its id (at most 16 attributes of 16 bytes), so packed layouts number from past that.
constexpr uint16_t kFirstPackedLayoutId = 0x200;

struct VertexElement {
    AttributeFormat format = AttributeFormat::kF32;
    uint8_t components = 0;   // 0: the layout has no such attribute
    uint16_t offset = 0;      // in the stored vertex

    uint32_t bytes() const { return format == AttributeFormat::kF32 ? components * 4u : components; }
};

struct VertexLayout {
    uint16_t id = 0;
    uint16_t mask = 0;            // the attributes, bit n for ATTRn
    uint16_t stride = 0;          // of a stored vertex: a multiple of 4
    uint16_t source_stride = 0;   // of the vertex it is made from: a float4 an attribute, in ascending order
    VertexElement element[kVertexAttributes];   // by the attribute's number
};

// What an attribute of the game's `type` is stored as, at offset 0.
VertexElement stored_as(uint8_t type);

// Layouts, interned: equal ones (the same attributes, stored the same way) are one object with one id. They stay where
// they are for the life of this object, so that a geometry may keep the pointer and the render thread may read it.
// One thread interns (the device's).
class VertexLayouts {
public:
    static constexpr uint32_t kCapacity = 0x10000u - kFirstPackedLayoutId;   // ids are 16 bits
    explicit VertexLayouts(uint32_t capacity = kCapacity) : capacity_(capacity) {}

    // The layout of vertices with the attributes of `mask`, attribute n of the game's type types[n] (16 entries; those
    // outside the mask are not read). Null for the float4 layout, which keeps the vertices as they are: when every
    // attribute would be stored as 4 floats, and when there is no room for another layout.
    const VertexLayout* intern(uint16_t mask, const uint8_t* types);
    size_t size() const { return layouts_.size(); }

private:
    const uint32_t capacity_;
    std::vector<std::unique_ptr<VertexLayout>> layouts_;   // a few dozen: searched in order
};

// One attribute of a packing, so that the loop over the vertices reads nothing else of the layout: the floats of the
// source vertex, the bytes of the stored one, and the form: 1 to 4 floats, or kColourForm.
struct PackRun {
    uint16_t from, to;
    uint8_t form;
};
constexpr uint8_t kColourForm = 5;
// The attributes of `layout` in order; the number of them.
uint32_t pack_runs(const VertexLayout& layout, PackRun (&runs)[kVertexAttributes]);

// Writes `count` stored vertices of `layout` at `dst` (layout.stride bytes each) from float4 vertices of
// layout.source_stride bytes. The writes go forward through `dst`, so it may be uncached memory.
void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst);

// The two forms of pack_vertices (vertex_layout_neon.cpp has the NEON one, which gives the same bytes); it takes the
// one the target has.
namespace portable {
void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst);
}
namespace neon {
void pack_vertices(const VertexLayout& layout, const float* vertices, uint32_t count, uint8_t* dst);
}

}  // namespace jet2gxm
