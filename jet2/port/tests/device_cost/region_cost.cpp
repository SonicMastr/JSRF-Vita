// What the triangles' cells of the region proof (gxm/region.h) cost to build. The walk is done once for each kept
// geometry, on the device thread. run.sh builds this as a binary of its own, since region.h takes gpu.h from the Jet2
// clone. It prints the time an index on this PC and sets no limit on it (the PC is often loaded): the limit is on the
// triangles walked.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <vector>

#include "region.h"

using namespace jet2::gxm;

namespace {

constexpr uint32_t kRing = 500;              // steps around
constexpr uint32_t kVertices = 2 * kRing;    // an inner and an outer one at each
constexpr uint32_t kIndices = 6 * kRing;     // two triangles a step, as a list
constexpr uint32_t kSlots = 4;
constexpr uint32_t kFloats = 4 * kSlots;     // a vertex's

// A ring of 1000 triangles around a hole of the texture. Each vertex has a world position, a normal, a colour and
// coordinates of two floats.
struct Ring {
    std::vector<float> vertices;
    std::vector<uint32_t> indices;
    CoordinateBox boxes[kSlots];

    Ring() {
        for (uint32_t step = 0; step < kRing; ++step) {
            const float angle = 6.2831853f * static_cast<float>(step) / kRing;
            const float c = std::cos(angle), s = std::sin(angle);
            for (const float radius : {0.3f, 0.45f})
                vertices.insert(vertices.end(), {300 * c, 300 * s, 100 + radius, 1,              // position
                                                 c, s, 0.5f, 1,                                  // normal
                                                 0.5f + 0.5f * c, 0.5f + 0.5f * s, 0.25f, 1,     // colour
                                                 0.5f + radius * c, 0.5f + radius * s, 0, 1});   // coordinates
        }
        for (uint32_t step = 0; step < kRing; ++step) {
            const uint32_t inner = 2 * step, outer = inner + 1;
            const uint32_t next_inner = 2 * ((step + 1) % kRing), next_outer = next_inner + 1;
            indices.insert(indices.end(), {inner, outer, next_inner, next_inner, outer, next_outer});
        }
        for (uint32_t slot = 0; slot < kSlots; ++slot)
            boxes[slot] = coordinate_box(vertices.data() + 4 * slot, kFloats, kVertices);
    }

    std::vector<TriangleCells> cells(uint32_t* walked) const {
        return triangle_cells(vertices.data(), kFloats, kSlots, kVertices, indices.data(), kIndices, boxes, walked);
    }
};

}  // namespace

TEST_CASE("region cost: a geometry's triangles are walked for its coordinate slot alone") {
    const Ring ring;
    uint32_t walked[kSlots] = {};
    const std::vector<TriangleCells> cells = ring.cells(walked);
    CHECK(walked[0] == 0);   // the position
    CHECK(walked[1] == 0);   // the normal
    CHECK(walked[2] == 0);   // the colour
    CHECK(walked[3] > 0);
    CHECK(walked[3] <= kIndices);
    REQUIRE(cells.size() == 2);   // the list's and the strip's
    for (const TriangleCells& kept : cells) CHECK(kept.slot == 3);

    double fastest = 1e30;
    for (int repeat = 0; repeat < 200; ++repeat) {
        const auto before = std::chrono::steady_clock::now();
        const std::vector<TriangleCells> again = ring.cells(nullptr);
        const auto after = std::chrono::steady_clock::now();
        REQUIRE(again.size() == cells.size());
        fastest = std::min(fastest, std::chrono::duration<double, std::nano>(after - before).count());
    }
    MESSAGE("triangle_cells: " << fastest / kIndices << " ns an index on this PC (" << kIndices << " indices, "
                               << walked[3] << " triangles of three in a row walked, the fastest of 200)");
}
