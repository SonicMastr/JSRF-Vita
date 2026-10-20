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
    FrontSnapshot cache;
    std::vector<uint8_t> bytes = pattern();
    CHECK_FALSE(cache.same_inputs(bytes.data(), 0));   // nothing seen yet
    CHECK(cache.same_inputs(bytes.data(), 0));
    const std::vector<uint8_t> copy = bytes;            // equal bytes elsewhere in memory match too
    CHECK(cache.same_inputs(copy.data(), 0));
}

TEST_CASE("a change to any one guarded byte misses the draw-state cache") {
    FrontSnapshot cache;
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
    FrontSnapshot cache;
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

TEST_CASE("a miss forgets every cached decision and starts a generation, and a hit keeps them") {
    FrontSnapshot cache;
    std::vector<uint8_t> bytes = pattern();
    CHECK(cache.generation() == 0);
    REQUIRE_FALSE(cache.same_inputs(bytes.data(), 0));
    CHECK(cache.generation() == 1);
    cache.has_pipeline = true;
    cache.has_pixel_key = true;
    REQUIRE(cache.same_inputs(bytes.data(), 0));
    CHECK(cache.generation() == 1);
    CHECK(cache.has_pipeline);
    CHECK(cache.has_pixel_key);
    bytes[kSnapshotBytes - 1] ^= 1;   // the high byte of D3D_g_RenderState[145]
    CHECK_FALSE(cache.same_inputs(bytes.data(), 3));
    CHECK(cache.generation() == 2);
    CHECK(cache.host_inputs() == 3u);
    CHECK(std::memcmp(cache.bytes(), bytes.data(), kSnapshotBytes) == 0);   // the generation's bytes, for the back
    CHECK_FALSE(cache.has_pipeline);
    CHECK_FALSE(cache.has_pixel_key);
}

// Spec M18-D4a item 2: the compare the front makes at every draw. On ARMv7 it is the 64-byte block compare over NEON
// lanes (snapshot_blocks_equal<NeonLanes>); elsewhere the portable loop. The block compare's logic is checked here with
// the portable lanes, at every offset and across misaligned buffers, so the PC tests the code the Vita runs except for
// its one-instruction lane operations.
namespace {

template <typename Compare>
void check_compare(Compare equal, const char* what) {
    INFO(what);
    for (size_t misalign_a = 0; misalign_a < 16; misalign_a += 5) {
        for (size_t misalign_b = 0; misalign_b < 16; misalign_b += 3) {
            CAPTURE(misalign_a);
            CAPTURE(misalign_b);
            std::vector<uint8_t> storage_a(kSnapshotBytes + 16), storage_b(kSnapshotBytes + 16);
            uint8_t* a = storage_a.data() + misalign_a;
            uint8_t* b = storage_b.data() + misalign_b;
            const std::vector<uint8_t> bytes = pattern();
            std::memcpy(a, bytes.data(), kSnapshotBytes);
            std::memcpy(b, bytes.data(), kSnapshotBytes);
            REQUIRE(equal(a, b));
            size_t wrong = 0;
            for (size_t offset = 0; offset < kSnapshotBytes; ++offset) {
                for (const uint8_t mask : {uint8_t(0x01), uint8_t(0x80), uint8_t(0xFF)}) {
                    b[offset] ^= mask;
                    if (equal(a, b)) ++wrong;
                    if (equal(b, a)) ++wrong;
                    b[offset] ^= mask;
                }
            }
            CHECK(wrong == 0);
            CHECK(equal(a, b));
        }
    }
}

}  // namespace

TEST_CASE("M18-D4a: the shadow compare finds a single changed byte at every offset, with any alignment") {
    static_assert(kSnapshotBytes == 17 * 64 + 8, "the block compare's 17 blocks and 8-byte tail");
    check_compare([](const uint8_t* a, const uint8_t* b) { return snapshot_bytes_equal(a, b); }, "snapshot_bytes_equal");
    check_compare([](const uint8_t* a, const uint8_t* b) { return snapshot_blocks_equal<PortableLanes>(a, b); },
                  "snapshot_blocks_equal<PortableLanes>");
}

namespace {
// Portable lanes that count the tests for a difference: on the Cortex-A9 each one moves a NEON result to the core
// registers, which waits for the NEON pipeline to drain.
struct CountingLanes : PortableLanes {
    static int& tests() {
        static int count = 0;
        return count;
    }
    static bool any(V v) {
        ++tests();
        return PortableLanes::any(v);
    }
};
}  // namespace

TEST_CASE("M18: the block compare tests for a difference once, whatever the bytes") {
    const std::vector<uint8_t> bytes = pattern();
    std::vector<uint8_t> other = bytes;
    for (const size_t changed : {size_t(0), size_t(65), size_t(17 * 64 - 1), size_t(17 * 64), size_t(kSnapshotBytes)}) {
        CAPTURE(changed);
        other = bytes;
        if (changed < kSnapshotBytes) other[changed] ^= 0x10;   // kSnapshotBytes: no change
        CountingLanes::tests() = 0;
        CHECK(snapshot_blocks_equal<CountingLanes>(bytes.data(), other.data()) == (changed == kSnapshotBytes));
        CHECK(CountingLanes::tests() == 1);
    }
}
