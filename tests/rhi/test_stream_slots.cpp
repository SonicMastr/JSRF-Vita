#include <doctest/doctest.h>
#include "gxm/stream_slots.h"

#include <limits>

using namespace rhi::gxm;

TEST_CASE("GXM stream slots remain owned until their stage notification") {
    StreamSlots slots(2, 256, CompletionStage::Vertex);
    StreamLease a{}, b{}, blocked{};
    REQUIRE(slots.acquire(a));
    REQUIRE(slots.acquire(b));
    CHECK_FALSE(slots.acquire(blocked));
    const auto first = slots.allocate(a, 17, 16);
    REQUIRE(first.has_value());
    CHECK(first->offset == 0);
    CHECK(first->size == 17);
    REQUIRE(slots.submit(a));
    REQUIRE(slots.submit(b));
    // Returning from execute, or the other pipeline stage completing, cannot
    // release vertex/index memory (SDK graphics guide 3.7, spec M16-D8).
    slots.observe(a.slot, CompletionStage::Fragment, a.notification);
    slots.observe(a.slot, CompletionStage::Vertex, a.notification + 1);
    CHECK_FALSE(slots.acquire(blocked));
    slots.observe(a.slot, CompletionStage::Vertex, a.notification);
    REQUIRE(slots.acquire(blocked));
    CHECK(blocked.slot == a.slot);
    CHECK(blocked.generation != a.generation);
    CHECK(blocked.notification != a.notification);
    CHECK_FALSE(slots.abort(a));
    CHECK_FALSE(slots.submit(a));
    CHECK_FALSE(slots.allocate(a, 8, 4).has_value());
    REQUIRE(slots.abort(blocked));
    // A late CPU poll for the old notification must not release a new scene.
    REQUIRE(slots.acquire(blocked));
    REQUIRE(slots.submit(blocked));
    slots.observe(blocked.slot, CompletionStage::Vertex, a.notification);
    CHECK_FALSE(slots.acquire(a));
}

TEST_CASE("GXM fragment resources wait for fragment completion") {
    StreamSlots slots(1, 256, CompletionStage::Fragment);
    StreamLease lease{}, next{};
    REQUIRE(slots.acquire(lease));
    REQUIRE(slots.submit(lease));
    slots.observe(lease.slot, CompletionStage::Vertex, lease.notification);
    CHECK_FALSE(slots.acquire(next));
    CHECK_FALSE(slots.abort(lease));
    slots.observe(lease.slot, CompletionStage::Fragment, lease.notification);
    REQUIRE(slots.acquire(next));
}

TEST_CASE("GXM stream allocations are bounded aligned and atomic on failure") {
    StreamSlots slots(2, 256, CompletionStage::Vertex);
    StreamLease lease{};
    REQUIRE(slots.acquire(lease));
    REQUIRE(slots.allocate(lease, 17, 16).has_value());
    REQUIRE(slots.remaining(lease).has_value());
    CHECK(*slots.remaining(lease) == 239);
    CHECK_FALSE(slots.allocate(lease, 256, 16).has_value());
    CHECK_FALSE(slots.allocate(lease, 1, 3).has_value());
    CHECK_FALSE(slots.allocate(lease, 1, 0).has_value());
    CHECK_FALSE(slots.allocate(lease, std::numeric_limits<size_t>::max(), 16).has_value());
    const auto tail = slots.allocate(lease, 224, 32);
    REQUIRE(tail.has_value());
    CHECK(tail->offset == 32);
    CHECK(tail->size == 224);
    CHECK_FALSE(slots.allocate(lease, 1, 1).has_value());
    REQUIRE(slots.abort(lease));
    REQUIRE(slots.acquire(lease));
    const auto reused = slots.allocate(lease, 256, 16);
    REQUIRE(reused.has_value());
    CHECK(reused->offset == 256); // Fair rotation to the next fixed slot.
    CHECK(slots.capacity() == 512);
    REQUIRE(slots.submit(lease));
    CHECK_FALSE(slots.remaining(lease).has_value());
    CHECK_FALSE(slots.allocate(lease, 1, 1).has_value());
    CHECK_FALSE(slots.submit(lease));
}

TEST_CASE("GXM empty or overflowing pools reject admission") {
    StreamLease lease{};
    StreamSlots empty(0, 256, CompletionStage::Vertex);
    CHECK_FALSE(empty.acquire(lease));
    StreamSlots zero_size(2, 0, CompletionStage::Vertex);
    CHECK_FALSE(zero_size.acquire(lease));
    StreamSlots overflow(2, std::numeric_limits<size_t>::max(), CompletionStage::Vertex);
    CHECK_FALSE(overflow.acquire(lease));
}
