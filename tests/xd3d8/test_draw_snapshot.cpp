// The draw-state cache (draw_snapshot.h; M16 plan, survey item 8): a draw reuses the previous draw's pipeline, pixel key
// and uniforms only while every guarded shadow byte and every host input is unchanged.
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "draw_snapshot.h"

using namespace xd3d8::detail;

namespace {

// A recognisable, non-repeating pattern, so a flipped byte can never land on a value the copy already holds.
std::vector<uint8_t> pattern() {
    std::vector<uint8_t> bytes(kSnapshotBytes);
    for (size_t i = 0; i < bytes.size(); ++i) bytes[i] = uint8_t(i * 7 + 3);
    return bytes;
}

}  // namespace

TEST_CASE("the guarded range is D3D_g_DeferredTextureState through D3D_g_RenderState[145]") {
    CHECK(kSnapshotBegin == 0x0019DEE0u);
    CHECK(kSnapshotEnd == 0x0019E328u);
    CHECK(kSnapshotBytes == 0x448u);
}

TEST_CASE("the draw-state cache matches only the inputs it saw last") {
    DrawStateCache cache;
    std::vector<uint8_t> bytes = pattern();
    CHECK_FALSE(cache.same_inputs(bytes.data(), 0));   // nothing seen yet
    CHECK(cache.same_inputs(bytes.data(), 0));
    const std::vector<uint8_t> copy = bytes;            // equal bytes elsewhere in memory match too
    CHECK(cache.same_inputs(copy.data(), 0));
}

TEST_CASE("a change to any one guarded byte misses the draw-state cache") {
    DrawStateCache cache;
    std::vector<uint8_t> bytes = pattern();
    REQUIRE_FALSE(cache.same_inputs(bytes.data(), 0));
    size_t missed = 0, rematched = 0;
    for (size_t i = 0; i < kSnapshotBytes; ++i) {
        bytes[i] ^= 0x80;
        if (!cache.same_inputs(bytes.data(), 0)) ++missed;   // the cache now holds the changed bytes ...
        bytes[i] ^= 0x80;
        if (!cache.same_inputs(bytes.data(), 0)) ++rematched;   // ... so the restored ones miss again
    }
    CHECK(missed == kSnapshotBytes);
    CHECK(rematched == kSnapshotBytes);
    CHECK(cache.same_inputs(bytes.data(), 0));
}

TEST_CASE("a change to any host input misses the draw-state cache") {
    DrawStateCache cache;
    const std::vector<uint8_t> bytes = pattern();
    REQUIRE_FALSE(cache.same_inputs(bytes.data(), 0));
    for (uint32_t bit = 0; bit < 5; ++bit) {
        CAPTURE(bit);
        CHECK_FALSE(cache.same_inputs(bytes.data(), 1u << bit));
        CHECK(cache.same_inputs(bytes.data(), 1u << bit));
        CHECK_FALSE(cache.same_inputs(bytes.data(), 0));
    }
}

TEST_CASE("the pixel key's host inputs: a pixel shader, then each stage's texture") {
    const bool none[4] = {false, false, false, false};
    const bool stage2[4] = {false, false, true, false};
    const bool all[4] = {true, true, true, true};
    CHECK(snapshot_host_inputs(false, none) == 0u);
    CHECK(snapshot_host_inputs(true, none) == 1u);
    CHECK(snapshot_host_inputs(false, stage2) == 8u);
    CHECK(snapshot_host_inputs(true, all) == 0x1Fu);
}

TEST_CASE("a miss forgets every cached value and a hit keeps them") {
    DrawStateCache cache;
    std::vector<uint8_t> bytes = pattern();
    REQUIRE_FALSE(cache.same_inputs(bytes.data(), 0));
    cache.has_pipeline = true;
    cache.has_pixel = true;
    cache.has_sampler = 0xF;
    REQUIRE(cache.same_inputs(bytes.data(), 0));
    CHECK(cache.has_pipeline);
    CHECK(cache.has_pixel);
    CHECK(cache.has_sampler == 0xF);
    bytes[kSnapshotBytes - 1] ^= 1;   // the high byte of D3D_g_RenderState[145]
    CHECK_FALSE(cache.same_inputs(bytes.data(), 0));
    CHECK_FALSE(cache.has_pipeline);
    CHECK_FALSE(cache.has_pixel);
    CHECK(cache.has_sampler == 0);
}
