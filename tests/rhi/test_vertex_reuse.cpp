// The SGX's vertex reuse (rhi/vertex_reuse.h): the 12-index FIFO the census simulates, a strip as a list, and the
// triangle order that reuses the FIFO best.
#include <doctest/doctest.h>
#include <rhi/vertex_reuse.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <random>
#include <vector>

namespace {

using Triangle = std::array<uint16_t, 3>;

std::vector<Triangle> triangles_of(const std::vector<uint16_t>& list) {
    std::vector<Triangle> out;
    for (size_t i = 0; i + 2 < list.size(); i += 3) out.push_back({list[i], list[i + 1], list[i + 2]});
    return out;
}

// A grid of `side` x `side` quads, two triangles each, in shuffled order: a mesh whose submitted order reuses badly.
std::vector<uint16_t> shuffled_grid(uint16_t side, unsigned seed) {
    std::vector<Triangle> tris;
    for (uint16_t y = 0; y < side; ++y)
        for (uint16_t x = 0; x < side; ++x) {
            const uint16_t a = uint16_t(y * (side + 1) + x), b = uint16_t(a + 1), c = uint16_t(a + side + 1),
                           d = uint16_t(c + 1);
            tris.push_back({a, c, b});
            tris.push_back({b, c, d});
        }
    std::mt19937 rng(seed);
    std::shuffle(tris.begin(), tris.end(), rng);
    std::vector<uint16_t> list;
    for (const Triangle& t : tris) list.insert(list.end(), t.begin(), t.end());
    return list;
}

}  // namespace

TEST_CASE("vertex reuse: the FIFO keeps the last 12 indices; a repeat inside them is not shaded, and does not refresh") {
    CHECK(rhi::kVertexReuseEntries == 12);
    const std::vector<uint16_t> shared = {0, 1, 2, 2, 1, 3};
    CHECK(rhi::shaded_vertices(shared.data(), shared.size()) == 4);
    // 0..12 are 13 new indices: 0 has left the FIFO, so it is shaded again.
    std::vector<uint16_t> evicts;
    for (uint16_t i = 0; i <= 12; ++i) evicts.push_back(i);
    evicts.push_back(0);
    CHECK(rhi::shaded_vertices(evicts.data(), evicts.size()) == 14);
    // A hit does not move an index to the front: 0 entered first and leaves first, even after its repeat.
    std::vector<uint16_t> fifo = {0};
    for (uint16_t i = 1; i <= 11; ++i) fifo.push_back(i);   // 0..11 fill the FIFO
    fifo.push_back(0);                                     // a hit
    fifo.push_back(12);                                    // evicts 0 (FIFO), not 1
    fifo.push_back(0);                                     // shaded again
    CHECK(rhi::shaded_vertices(fifo.data(), fifo.size()) == 14);
}

TEST_CASE("vertex reuse: a strip as a list keeps each triangle's winding and drops the degenerate ones") {
    // D3D's (and GXM's) strip: triangle i is (s[i], s[i+1], s[i+2]), with the first two swapped when i is odd.
    const std::vector<uint16_t> strip = {0, 1, 2, 3, 4};
    CHECK(rhi::strip_to_list(strip.data(), strip.size()) == std::vector<uint16_t>{0, 1, 2, 2, 1, 3, 2, 3, 4});
    // Repeated indices join two strips: the triangles that hold one twice draw nothing and go. The last is triangle 5,
    // odd, so its first two indices are swapped.
    const std::vector<uint16_t> joined = {0, 1, 2, 2, 5, 5, 6, 7};
    CHECK(rhi::strip_to_list(joined.data(), joined.size()) == std::vector<uint16_t>{0, 1, 2, 6, 5, 7});
    const std::vector<uint16_t> short_strip = {0, 1};
    CHECK(rhi::strip_to_list(short_strip.data(), short_strip.size()).empty());
}

TEST_CASE("vertex reuse: the optimized order keeps every triangle as it was and shades far fewer vertices") {
    std::vector<uint16_t> list = shuffled_grid(20, 7);
    const uint32_t before = rhi::shaded_vertices(list.data(), list.size());
    std::vector<Triangle> original = triangles_of(list);
    rhi::optimize_for_reuse(list.data(), list.size());
    std::vector<Triangle> reordered = triangles_of(list);
    // The same triangles, each with its own index order (so its winding): only their order changed.
    std::sort(original.begin(), original.end());
    std::sort(reordered.begin(), reordered.end());
    CHECK(original == reordered);
    const uint32_t after = rhi::shaded_vertices(list.data(), list.size());
    const double per_triangle = double(after) / double(list.size() / 3);
    CAPTURE(before);
    CAPTURE(after);
    CHECK(after < before);
    CHECK(per_triangle < 0.8);   // a 20 x 20 grid has 441 vertices for 800 triangles: 0.55 a triangle at best
}

TEST_CASE("vertex reuse: the optimizer leaves empty and single-triangle lists alone") {
    std::vector<uint16_t> one = {3, 1, 2};
    rhi::optimize_for_reuse(one.data(), one.size());
    CHECK(one == std::vector<uint16_t>{3, 1, 2});
    std::vector<uint16_t> none;
    rhi::optimize_for_reuse(none.data(), 0);
    CHECK(rhi::shaded_vertices(none.data(), 0) == 0);
}
