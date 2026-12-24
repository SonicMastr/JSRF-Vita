// A mesh kept with its vertices stored compactly (gxm/vertex_layout.h) as the render thread plays it: the resource
// worker packs the memory, and the draw's vertex program is patched for the layout.
#include <doctest.h>

#include <cstring>
#include <vector>

#include "sink_rig.h"

using namespace jet2::gxm;
using sink_test::Rig;

namespace {

// Position float3, colour, coordinates float2: the float4 vertices the host gives, and the bytes they are stored as.
constexpr uint16_t kMask = 1u | 1u << 3 | 1u << 9;
const std::vector<float> kVertices = {1, 2, 3, 1,  1, 0, 0, 1,      0.25f, 0.5f, 0, 1,
                                      4, 5, 6, 1,  0, 1, 0, 0,      0.75f, 0,    0, 1,
                                      7, 8, 9, 1,  0, 0, 1, 1,      1,     1,    0, 1};

std::vector<uint8_t> packed_bytes() {
    const float positions[3][3] = {{1, 2, 3}, {4, 5, 6}, {7, 8, 9}};
    const uint8_t colours[3][4] = {{255, 0, 0, 255}, {0, 255, 0, 0}, {0, 0, 255, 255}};
    const float coordinates[3][2] = {{0.25f, 0.5f}, {0.75f, 0}, {1, 1}};
    std::vector<uint8_t> out(3 * 24);
    for (int i = 0; i < 3; ++i) {
        std::memcpy(&out[24 * i], positions[i], 12);
        std::memcpy(&out[24 * i + 12], colours[i], 4);
        std::memcpy(&out[24 * i + 16], coordinates[i], 8);
    }
    return out;
}

}  // namespace

TEST_CASE("a kept mesh stored packed holds the packed bytes and its draw's program reads them") {
    Rig rig;
    gpu::Texture colour, depth;
    rig.create_target(colour, 640, 480);
    rig.create_target(depth, 640, 480, gpu::FORMAT_DEPTH);
    gpu::Shader vertex;   // not in the bank: the fallback for a colour and a coordinate set reads ATTR0, 3 and 9
    rig.create_shader(vertex, gpu::STAGE_VERTEX, "a vertex program of no bank", kMask);
    rig.play();

    jet2gxm::VertexLayouts layouts;
    uint8_t types[16] = {};
    types[0] = 0x32;
    types[3] = 0x40;
    types[9] = 0x22;
    const jet2gxm::VertexLayout* layout = layouts.intern(kMask, types);
    REQUIRE(layout);
    gpu::Geometry mesh;
    const uint32_t indices[3] = {0, 1, 2};
    std::string err;
    mesh.kept = rig.storage.geometry.reserve(48, 3, 3, err, layout);
    REQUIRE_MESSAGE(mesh.kept != nullptr, err);
    CHECK(rig.recorder.create_geometry(&mesh, kVertices.data(), 48, 3, indices, 3));
    rig.play();
    CHECK(rig.staging.live() == 0);
    CHECK_FALSE(mesh.broken.load());
    const std::vector<uint8_t> stored = packed_bytes();
    CHECK(std::memcmp(mesh.kept->vertices(), stored.data(), stored.size()) == 0);
    CHECK(std::memcmp(mesh.kept->indices(), std::vector<uint16_t>{0, 1, 2}.data(), 6) == 0);

    gpu::Draw d = rig.draw(&colour, &depth);
    d.geometry = &mesh;
    d.vertexShader = &vertex;
    d.vertices = nullptr;
    d.indices = nullptr;
    d.indexCount = 3;
    d.stride = 48;
    fake_gxm::clear_log();
    rig.submit(d);
    CHECK(fake_gxm::lines("draw").size() == 1);
    REQUIRE(rig.patcher.vertex_patches.size() == 1);
    const VertexPatch& patch = rig.patcher.vertex_patches[0];
    CHECK(patch.stride == 24);
    CHECK_FALSE(patch.index32);
    REQUIRE(patch.count == 3);
    const uint16_t offsets[3] = {0, 12, 16};
    const jet2gxm::AttributeFormat formats[3] = {jet2gxm::AttributeFormat::kF32, jet2gxm::AttributeFormat::kU8N,
                                                 jet2gxm::AttributeFormat::kF32};
    const int components[3] = {3, 4, 2};
    for (int i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(patch.slots[i].offset == offsets[i]);
        CHECK(patch.slots[i].format == formats[i]);
        CHECK(int(patch.slots[i].components) == components[i]);
    }
}
