// How kept geometry is stored (gxm/vertex_layout.h): the formats of the game's types, the layouts and their ids, and the
// packed bytes of a vertex.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "vertex_layout.h"

using namespace jet2gxm;

namespace {

constexpr AttributeFormat kF32 = AttributeFormat::kF32, kU8N = AttributeFormat::kU8N;

void check_stored(uint8_t type, AttributeFormat format, unsigned components) {
    CAPTURE(int(type));
    const VertexElement element = stored_as(type);
    CHECK(element.format == format);
    CHECK(int(element.components) == int(components));
    CHECK(element.bytes() % 4 == 0);   // whole words: the GPU's fetch cannot run past a vertex
}

// The game's types of the attributes of a mask, the others left as an unknown type.
struct Types {
    uint8_t type[16] = {};
    Types(std::initializer_list<std::pair<unsigned, uint8_t>> set) {
        for (const auto& [attribute, value] : set) type[attribute] = value;
    }
};

}  // namespace

TEST_CASE("floats are stored as they are, colours and bytes as four normalised bytes") {
    check_stored(0x12, kF32, 1);
    check_stored(0x22, kF32, 2);
    check_stored(0x32, kF32, 3);
    check_stored(0x42, kF32, 4);
    check_stored(0x40, kU8N, 4);
    check_stored(0x44, kU8N, 4);
}

TEST_CASE("every other type is three floats where the host always gives w = 1, else four") {
    check_stored(0x16, kF32, 3);   // packed normal
    check_stored(0x15, kF32, 3);   // shorts of 1 to 3 components
    check_stored(0x25, kF32, 3);
    check_stored(0x35, kF32, 3);
    check_stored(0x11, kF32, 3);
    check_stored(0x31, kF32, 3);
    check_stored(0x14, kF32, 3);   // bytes of 1 to 3 components
    check_stored(0x34, kF32, 3);
    check_stored(0x02, kF32, 3);   // no data: the host writes 0, 0, 0, 1
    check_stored(0x00, kF32, 4);   // a colour's kind, not the colour: its w is the data's
    check_stored(0x45, kF32, 4);   // four shorts
    check_stored(0x41, kF32, 4);
    check_stored(0x72, kF32, 4);   // w is the third float
    check_stored(0x52, kF32, 4);   // more than four components: four copied
}

TEST_CASE("a layout puts the attributes of its mask one after another, a multiple of 4") {
    VertexLayouts layouts;
    // position float3, colour, coordinates float2, packed normal
    const Types types{{0, 0x32}, {3, 0x40}, {9, 0x22}, {2, 0x16}};
    const VertexLayout* layout = layouts.intern(1u << 0 | 1u << 2 | 1u << 3 | 1u << 9, types.type);
    REQUIRE(layout != nullptr);
    CHECK(layout->mask == 0x20D);
    CHECK(layout->source_stride == 4 * 16);
    CHECK(layout->element[0].offset == 0);
    CHECK(layout->element[0].components == 3);
    CHECK(layout->element[2].offset == 12);
    CHECK(layout->element[2].components == 3);
    CHECK(layout->element[3].offset == 24);
    CHECK(layout->element[3].format == kU8N);
    CHECK(layout->element[9].offset == 28);
    CHECK(layout->element[9].components == 2);
    CHECK(layout->stride == 36);
    CHECK(layout->element[1].components == 0);   // not in the mask
    CHECK(layout->id >= kFirstPackedLayoutId);
}

TEST_CASE("equal layouts are one; a layout of float4s alone is the float4 layout") {
    VertexLayouts layouts;
    const Types a{{0, 0x32}, {3, 0x40}};
    const Types b{{0, 0x16}, {3, 0x44}, {5, 0x32}};   // stored the same for the mask: 3 floats and 4 bytes
    const Types c{{0, 0x22}, {3, 0x40}};
    const VertexLayout* first = layouts.intern(0x9, a.type);
    REQUIRE(first);
    CHECK(layouts.intern(0x9, b.type) == first);
    const VertexLayout* second = layouts.intern(0x9, c.type);
    REQUIRE(second);
    CHECK(second != first);
    CHECK(second->id != first->id);
    CHECK(layouts.intern(0xD, a.type) != first);   // another mask
    CHECK(layouts.size() == 3);
    const Types all{{0, 0x42}, {3, 0x45}};
    CHECK(layouts.intern(0x9, all.type) == nullptr);
    CHECK(layouts.intern(0, a.type) == nullptr);
    CHECK(layouts.size() == 3);
}

TEST_CASE("layouts past the room there is take the float4 layout; those made stay where they are") {
    VertexLayouts layouts(2);
    const Types types{{0, 0x32}};
    const VertexLayout* one = layouts.intern(1, types.type);
    const VertexLayout* two = layouts.intern(3, Types{{0, 0x32}, {1, 0x22}}.type);
    REQUIRE(one);
    REQUIRE(two);
    CHECK(layouts.intern(5, Types{{0, 0x32}, {2, 0x22}}.type) == nullptr);
    CHECK(layouts.intern(1, types.type) == one);
}

TEST_CASE("packing keeps the floats' bits and writes each colour's byte") {
    VertexLayouts layouts;
    const Types types{{0, 0x32}, {3, 0x40}, {9, 0x22}, {10, 0x12}};
    const VertexLayout* layout = layouts.intern(1u | 1u << 3 | 1u << 9 | 1u << 10, types.type);
    REQUIRE(layout);
    REQUIRE(layout->stride == 12 + 4 + 8 + 4);
    // two vertices: a float4 an attribute; the components not stored are wrong on purpose
    std::vector<float> vertices = {1, -2, 3.5f, 99, /* colour */ 0, 1, 128 * (1.0f / 255), 255 * (1.0f / 255),
                                   /* uv */ 0.25f, 0.75f, 7, 7, /* one */ -0.0f, 5, 5, 5,
                                   4, 5, 6, 99, 1.0f / 255, 2 * (1.0f / 255), 3 * (1.0f / 255), 4 * (1.0f / 255),
                                   8, 9, 7, 7, 10, 5, 5, 5};
    std::vector<uint8_t> out(2 * layout->stride + 4, 0xEE);
    pack_vertices(*layout, vertices.data(), 2, out.data());
    const auto floats = [&](size_t at, unsigned count) {
        std::vector<float> values(count);
        std::memcpy(values.data(), out.data() + at, 4 * count);
        return values;
    };
    const auto bytes = [&](size_t at) { return std::vector<uint8_t>(out.begin() + at, out.begin() + at + 4); };
    CHECK(floats(0, 3) == std::vector<float>{1, -2, 3.5f});
    CHECK(bytes(12) == std::vector<uint8_t>{0, 255, 128, 255});
    CHECK(floats(16, 2) == std::vector<float>{0.25f, 0.75f});
    uint32_t one = 0;
    std::memcpy(&one, out.data() + 24, 4);
    CHECK(one == 0x80000000u);   // -0 stays -0
    const size_t second = layout->stride;
    CHECK(floats(second, 3) == std::vector<float>{4, 5, 6});
    CHECK(bytes(second + 12) == std::vector<uint8_t>{1, 2, 3, 4});
    CHECK(floats(second + 16, 2) == std::vector<float>{8, 9});
    CHECK(std::vector<uint8_t>(out.end() - 4, out.end()) == std::vector<uint8_t>(4, 0xEE));
}

TEST_CASE("every byte of a colour comes back from the host's c * (1 / 255)") {
    VertexLayouts layouts;
    const Types types{{3, 0x40}, {4, 0x44}};
    const VertexLayout* layout = layouts.intern(1u << 3 | 1u << 4, types.type);
    REQUIRE(layout);
    std::vector<float> vertices;
    std::vector<uint8_t> wanted;
    for (unsigned c = 0; c < 256; ++c) {
        // FetchAttribute: (channel) * (1.0f / 255), for both the colour and the bytes
        for (unsigned k = 0; k < 8; ++k) {
            const uint8_t value = static_cast<uint8_t>(k & 1 ? 255 - c : c);
            vertices.push_back(value * (1.0f / 255));
            wanted.push_back(value);
        }
    }
    std::vector<uint8_t> out(256 * layout->stride);
    pack_vertices(*layout, vertices.data(), 256, out.data());
    CHECK(out == wanted);
}
