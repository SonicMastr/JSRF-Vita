// Kept geometry (gpu::Device::CreateGeometry): one block of vertices then indices, 16-bit where libgxm allows.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "fake_memory.h"
#include "geometry.h"

using namespace jet2gxm;
using jet2gxm::test::FakeMemory;

TEST_CASE("indices are 16-bit while every vertex is below libgxm's 64000") {
    GeometryPlan plan;
    std::string err;
    REQUIRE(plan_geometry(32, 3, 6, plan, err));
    CHECK(plan.index16);
    CHECK(plan.vertex_bytes == 96);
    CHECK(plan.index_offset == 96);
    CHECK(plan.index_bytes == 12);
    CHECK(plan.bytes == 108);
    REQUIRE(plan_geometry(16, 64000, 3, plan, err));
    CHECK(plan.index16);
    REQUIRE(plan_geometry(16, 64001, 3, plan, err));
    CHECK_FALSE(plan.index16);
    CHECK(plan.index_bytes == 12);
}

TEST_CASE("empty geometry and a stride that is not whole floats are refused") {
    GeometryPlan plan;
    std::string err;
    CHECK_FALSE(plan_geometry(16, 0, 3, plan, err));
    CHECK_FALSE(plan_geometry(16, 3, 0, plan, err));
    CHECK_FALSE(plan_geometry(18, 3, 3, plan, err));
    CHECK_FALSE(plan_geometry(0, 3, 3, plan, err));
}

TEST_CASE("vertices are copied and indices narrowed; an index past the vertices is refused") {
    GeometryPlan plan;
    std::string err;
    REQUIRE(plan_geometry(16, 3, 3, plan, err));
    const float vertices[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    const uint32_t indices[3] = {2, 0, 1};
    std::vector<uint8_t> out(plan.bytes, 0);
    REQUIRE(write_geometry(plan, vertices, indices, out.data(), err));
    CHECK(std::memcmp(out.data(), vertices, 48) == 0);
    uint16_t narrow[3];
    std::memcpy(narrow, out.data() + plan.index_offset, 6);
    CHECK(narrow[0] == 2);
    CHECK(narrow[1] == 0);
    CHECK(narrow[2] == 1);

    const uint32_t past[3] = {0, 1, 3};
    CHECK_FALSE(write_geometry(plan, vertices, past, out.data(), err));
    CHECK_FALSE(err.empty());
}

TEST_CASE("reserved geometry is planned and allocated, and written later") {
    FakeMemory memory;
    GpuArena arena(memory, geometry_arena_spec());
    std::string err;
    REQUIRE(arena.init(err));
    GeometryStore store(arena);
    KeptGeometry* geometry = store.reserve(16, 4, 6, err);
    REQUIRE_MESSAGE(geometry != nullptr, err);
    CHECK(geometry->plan.vertex_bytes == 64);
    CHECK(geometry->plan.index_bytes == 12);
    CHECK(geometry->indices() == geometry->memory.data + 64);
    CHECK(store.live_count() == 1);
    CHECK(store.reserve(16, 0, 6, err) == nullptr);
    CHECK(store.live_count() == 1);
    const std::vector<float> vertices(16, 1.0f);
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 4};  // 4 names no vertex: create() gives the memory back
    CHECK(store.create(vertices.data(), 16, 4, indices, 6, err) == nullptr);
    CHECK(store.live_count() == 1);
}

TEST_CASE("kept geometry is freed after its last frame") {
    FakeMemory memory;
    ArenaSpec spec = geometry_arena_spec();
    spec.primary_bytes = 256u << 10;
    GpuArena arena(memory, spec);
    std::string err;
    REQUIRE(arena.init(err));
    GeometryStore store(arena);
    const std::vector<float> vertices(16, 1.0f);
    const uint32_t indices[6] = {0, 1, 2, 2, 1, 3};
    KeptGeometry* geometry = store.create(vertices.data(), 16, 4, indices, 6, err);
    REQUIRE_MESSAGE(geometry != nullptr, err);
    CHECK(geometry->vertices() == geometry->memory.data);
    CHECK(geometry->indices() == geometry->memory.data + 64);
    CHECK(store.live_count() == 1);
    store.note_use(*geometry, 2);
    store.release(geometry);
    store.retire(1);
    CHECK(store.live_count() == 1);
    store.retire(2);
    CHECK(store.live_count() == 0);
    CHECK(arena.stats().live_bytes == 0);

    const uint32_t bad[3] = {0, 1, 4};
    CHECK(store.create(vertices.data(), 16, 4, bad, 3, err) == nullptr);
    CHECK(arena.stats().live_bytes == 0);
}
