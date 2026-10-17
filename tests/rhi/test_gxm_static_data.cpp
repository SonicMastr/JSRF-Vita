#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <string>
#include <vector>

#include "gxm/m17/static_data.h"
#include "gxm/m17/vertex_inputs.h"

// The arena's first block (static_data.h) is described once: one layout with no overlap, one writer, one check.
using namespace rhi;
using namespace rhi::gxm::m17;

namespace {

std::array<float, 4> float4_at(const std::vector<uint8_t>& block, uint32_t offset) {
    std::array<float, 4> value{};
    std::memcpy(value.data(), block.data() + offset, sizeof value);
    return value;
}

std::vector<uint8_t> filled_block() {
    std::vector<uint8_t> block(kArenaPrefixBytes, 0xCD);   // stale bytes must all be overwritten
    fill_arena_prefix(block.data());
    return block;
}

}  // namespace

TEST_CASE("the arena's first block keeps the zero input, defaults, white texel and present quad apart") {
    // The layout of the integration (spec M17-D9a, D13): zero input 0, fixed defaults 64, white texel 256, present quad
    // 512 and its indices 768. The static_asserts in static_data.h already forbid overlap at compile time; this pins
    // the numbers so a move is a deliberate act.
    CHECK(kArenaPrefixBytes == 1024);
    CHECK(kZeroInputOffset == 0);
    CHECK(kFixedDefaultsOffset == 64);
    CHECK(kWhiteTexelOffset == 256);
    CHECK(kPresentVertexOffset == 512);
    CHECK(kPresentIndexOffset == 768);

    struct Range { const char* name; uint32_t begin, end; };
    const Range ranges[] = {
        {"zero input", kZeroInputOffset, kZeroInputOffset + kZeroInputBytes},
        {"fixed defaults", kFixedDefaultsOffset, kFixedDefaultsOffset + kFixedDefaultsBytes},
        {"white texel", kWhiteTexelOffset, kWhiteTexelOffset + kWhiteTexelReserved},
        {"present vertices", kPresentVertexOffset, kPresentVertexOffset + kPresentVertexBytes},
        {"present indices", kPresentIndexOffset, kPresentIndexOffset + kPresentIndexBytes},
    };
    for (size_t i = 0; i < std::size(ranges); ++i) {
        CHECK_MESSAGE(ranges[i].end <= kArenaPrefixBytes, ranges[i].name);
        for (size_t j = i + 1; j < std::size(ranges); ++j)
            CHECK_MESSAGE((ranges[i].end <= ranges[j].begin || ranges[j].end <= ranges[i].begin),
                          ranges[i].name << " overlaps " << ranges[j].name);
    }
}

TEST_CASE("the fixed-function defaults are D3D's, the values of the GLES2 backend") {
    const std::vector<uint8_t> block = filled_block();
    const auto slot = [&](AttribSlot s) { return float4_at(block, kFixedDefaultsOffset + kFixedDefaultsStride * uint32_t(s)); };
    // libs/rhi/src/gles2/gles2_backend.cpp:67-69, kDefaultAttributes, in AttribSlot order:
    //   {0,0,0,1} {0,0,0,0} {1,1,1,1} {0,0,0,0} {0,0,0,1} {0,0,0,1} {0,0,0,1} {0,0,0,1}
    CHECK(slot(AttribSlot::Position) == std::array<float, 4>{0, 0, 0, 1});
    CHECK(slot(AttribSlot::Normal) == std::array<float, 4>{0, 0, 0, 0});
    CHECK(slot(AttribSlot::Diffuse) == std::array<float, 4>{1, 1, 1, 1});
    CHECK(slot(AttribSlot::Specular) == std::array<float, 4>{0, 0, 0, 0});
    for (AttribSlot uv : {AttribSlot::Tex0, AttribSlot::Tex1, AttribSlot::Tex2, AttribSlot::Tex3})
        CHECK(slot(uv) == std::array<float, 4>{0, 0, 0, 1});
    // Point size 1 as a Float1 widened to (x, 0, 0, 1) (spec M17-D9a); GLES2 has no default for this slot.
    CHECK(slot(AttribSlot::PointSize) == std::array<float, 4>{1, 0, 0, 1});
    CHECK(float4_at(block, kZeroInputOffset) == std::array<float, 4>{0, 0, 0, 0});
}

TEST_CASE("the white texel and the present quad survive next to the defaults") {
    const std::vector<uint8_t> block = filled_block();
    for (uint32_t i = 0; i < kWhiteTexelBytes; ++i) CHECK(block[kWhiteTexelOffset + i] == 0xFF);
    const PresentQuad quad = present_quad();
    CHECK(std::memcmp(block.data() + kPresentVertexOffset, quad.vertices, sizeof quad.vertices) == 0);
    CHECK(std::memcmp(block.data() + kPresentIndexOffset, quad.indices, sizeof quad.indices) == 0);
    // Every byte that is not one of those items is zero: no stale byte of the memblock stays in the first block.
    size_t stray = 0;
    for (uint32_t i = 0; i < kArenaPrefixBytes; ++i) {
        const bool used = (i >= kFixedDefaultsOffset && i < kFixedDefaultsOffset + kFixedDefaultsBytes) ||
                          (i >= kWhiteTexelOffset && i < kWhiteTexelOffset + kWhiteTexelBytes) ||
                          (i >= kPresentVertexOffset && i < kPresentVertexOffset + kPresentVertexBytes) ||
                          (i >= kPresentIndexOffset && i < kPresentIndexOffset + kPresentIndexBytes);
        if (!used && block[i] != 0) ++stray;
    }
    CHECK(stray == 0);
}

TEST_CASE("arena_prefix_intact accepts the written block and names the first damaged byte") {
    std::vector<uint8_t> block = filled_block();
    std::string why;
    CHECK(arena_prefix_intact(block.data(), why));
    // The old second writer zeroed 1,024 bytes and erased the present quad: this is what the check must catch.
    std::memset(block.data(), 0, block.size());
    CHECK_FALSE(arena_prefix_intact(block.data(), why));
    // The first byte that differs is the first non-zero byte of the intact block: the position default's w = 1.0f
    // (00 00 80 3F), whose third byte is non-zero.
    const std::vector<uint8_t> intact = filled_block();
    const size_t first_nonzero = size_t(std::find_if(intact.begin(), intact.end(), [](uint8_t b) { return b != 0; }) - intact.begin());
    CHECK(first_nonzero == kFixedDefaultsOffset + 3 * 4 + 2);
    CHECK(why.find("byte " + std::to_string(first_nonzero)) != std::string::npos);
    block = filled_block();
    block[kPresentIndexOffset] ^= 1;
    CHECK_FALSE(arena_prefix_intact(block.data(), why));
    CHECK(why.find("byte " + std::to_string(kPresentIndexOffset)) != std::string::npos);
}

TEST_CASE("the vertex inputs name offsets inside the constant block") {
    FixedVertexKey key;
    key.mode = VertexMode::FixedFunction;
    // A fixed-function draw that supplies only Position reads the missing slots from the defaults, 16 bytes apart.
    VertexLayout layout;
    layout.stride = 16;
    layout.count = 1;
    layout.attributes[0] = VertexAttribute{AttribSlot::Position, AttribType::Float4, 0};
    VertexInputs inputs;
    std::string reason;
    REQUIRE(fixed_vertex_inputs(key, layout, inputs, reason));
    bool saw_default = false;
    for (const VertexInput& input : inputs.inputs) {
        if (input.stream != 1) continue;
        saw_default = true;
        CHECK(input.offset == kFixedDefaultsOffset + kFixedDefaultsStride * input.id);
        CHECK(input.offset + kFixedDefaultsStride <= kWhiteTexelOffset);
    }
    CHECK(saw_default);
}
