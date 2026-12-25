// The boxes of the stage models' meshes (game/mesh_boxes.h, M68): made from a mesh description's vertices, and kept by
// Progress until the model goes.
#include <math.h>
#include <string.h>

#include <vector>

#include "../../game/mesh_boxes.h"
#include "doctest.h"

namespace {

// MUSASHI/MeshDescription.hpp's fields that the boxes read, in its names.
struct Description {
    const uint8_t * vertices;
    uint32_t vertexCount;
    uint32_t flags;
    uint32_t stride;
};

// count vertices of stride bytes, position first and the rest filled with NaN; the positions are (i, -2 i, 10 + i % 3).
std::vector<uint8_t> vertices(unsigned count, unsigned stride) {
    std::vector<uint8_t> bytes((size_t)count * stride, 0xFF);
    for (unsigned i = 0; i < count; i++) {
        const float position[3] = {(float)i, -2.0f * (float)i, 10.0f + (float)(i % 3)};
        memcpy(bytes.data() + (size_t)i * stride, position, sizeof position);
    }
    return bytes;
}

void check_box(const engine::Box & box) {
    CHECK(box.centre[0] == 3.5f);      // 0 to 7
    CHECK(box.centre[1] == -7.0f);     // -14 to 0
    CHECK(box.centre[2] == 11.0f);     // 10 to 12
    CHECK(box.centre[3] == 1.0f);
    CHECK(box.half[0] == 3.5f);
    CHECK(box.half[1] == 7.0f);
    CHECK(box.half[2] == 1.0f);
    CHECK(box.half[3] == 0.0f);
}

}  // namespace

TEST_CASE("mesh box: the vertices' positions, at two strides") {
    for (const unsigned stride : {12u, 36u}) {
        const std::vector<uint8_t> bytes = vertices(8, stride);
        const Description mesh = {bytes.data(), 8, 0x102, stride};   // XYZ, one texture coordinate
        engine::Box box;
        CHECK(jet2::boxes::mesh_box(&mesh, &box));
        check_box(box);
    }
}

TEST_CASE("mesh box: a position kind that does not start with three floats to draw gets none") {
    const std::vector<uint8_t> bytes = vertices(8, 24);
    // XYZRHW (screen space) and the blended kinds (XYZB1 to B4), whose position a draw may move
    for (const uint32_t layout : {0x004u, 0x006u, 0x008u, 0x00Au, 0x00Cu, 0x00Eu, 0x000u, 0x104u, 0x1116u}) {
        const Description mesh = {bytes.data(), 8, layout, 24};
        engine::Box box;
        CHECK_FALSE(jet2::boxes::mesh_box(&mesh, &box));
        CHECK(box.centre[3] == 0.0f);
    }
}

TEST_CASE("mesh box: no model, no vertices, a short stride or a position that is not a number") {
    std::vector<uint8_t> bytes = vertices(8, 24);
    engine::Box box;
    CHECK_FALSE(jet2::boxes::mesh_box((const Description *)nullptr, &box));
    CHECK(box.centre[3] == 0.0f);
    for (Description mesh : {Description{nullptr, 8, 2, 24}, Description{bytes.data(), 0, 2, 24},
                             Description{bytes.data(), 8, 2, 8}}) {
        CHECK_FALSE(jet2::boxes::mesh_box(&mesh, &box));
        CHECK(box.centre[3] == 0.0f);
    }
    const Description mesh = {bytes.data(), 8, 2, 24};
    for (const float poison : {(float)NAN, (float)INFINITY, -(float)INFINITY}) {
        std::vector<uint8_t> bad = bytes;
        memcpy(bad.data() + 5 * 24 + 4, &poison, 4);
        const Description with = {bad.data(), 8, 2, 24};
        CHECK_FALSE(jet2::boxes::mesh_box(&with, &box));
        CHECK(box.centre[3] == 0.0f);
    }
    CHECK(jet2::boxes::mesh_box(&mesh, &box));
}

TEST_CASE("mesh box: the box holds every vertex, whatever the rounding of its centre") {
    std::vector<uint8_t> bytes = vertices(2, 12);
    const float low[3] = {0.1f, -1000.1f, 1.0f}, high[3] = {1.1f, 3000.3f, 1.0f};
    memcpy(bytes.data(), low, sizeof low);
    memcpy(bytes.data() + 12, high, sizeof high);
    const Description mesh = {bytes.data(), 2, 2, 12};
    engine::Box box;
    REQUIRE(jet2::boxes::mesh_box(&mesh, &box));
    for (int k = 0; k < 3; k++) {
        CHECK(box.centre[k] - box.half[k] <= low[k]);
        CHECK(box.centre[k] + box.half[k] >= high[k]);
    }
    CHECK(box.half[2] == 0.0f);
}

namespace {

engine::Box * made(float marker) {
    engine::Box * boxes = (engine::Box *)malloc(2 * sizeof(engine::Box));
    memset(boxes, 0, 2 * sizeof(engine::Box));
    boxes[0].centre[0] = marker;
    return boxes;
}

}  // namespace

TEST_CASE("mesh boxes: kept by model until it goes, and replaced when a new one is made at its address") {
    jet2::boxes::Table table;
    char models[40], meshes[40], other_meshes;
    // kept in any order
    for (int i = 0; i < 40; i++) table.keep(&models[(i * 17) % 40], &meshes[(i * 17) % 40], 2, made((float)((i * 17) % 40)));
    CHECK(table.size() == 40);
    for (int i = 0; i < 40; i++) {
        const engine::Box * boxes = table.find(&models[i], &meshes[i], 2);
        REQUIRE(boxes != nullptr);
        CHECK(boxes[0].centre[0] == (float)i);
        CHECK(table.find(&models[i], &other_meshes, 2) == nullptr);   // another mesh array: another model
        CHECK(table.find(&models[i], &meshes[i], 3) == nullptr);
    }
    table.forget(&models[7]);
    CHECK(table.find(&models[7], &meshes[7], 2) == nullptr);
    CHECK(table.find(&models[8], &meshes[8], 2) != nullptr);
    CHECK(table.size() == 39);
    table.forget(&models[7]);   // nothing to forget
    CHECK(table.size() == 39);
    table.keep(&models[8], &meshes[8], 2, made(80.0f));   // a new model at the address of an old one
    CHECK(table.size() == 39);
    CHECK(table.find(&models[8], &meshes[8], 2)[0].centre[0] == 80.0f);
    table.keep(&models[9], &meshes[9], 2, nullptr);       // ... whose boxes there was no memory for
    CHECK(table.find(&models[9], &meshes[9], 2) == nullptr);
    CHECK(table.size() == 38);
    for (int i = 0; i < 40; i++) table.forget(&models[i]);
    CHECK(table.size() == 0);
}
