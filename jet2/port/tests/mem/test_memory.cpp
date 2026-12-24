// The budget table, the free-extent allocator and the arena with deferred free and overflow segments.
#include <doctest.h>

#include <cstring>
#include <string>
#include <vector>

#include "fake_memory.h"
#include "memory.h"

using namespace jet2gxm;
using jet2gxm::test::FakeMemory;

TEST_CASE("serials compare across the 32-bit wrap") {
    CHECK(serial_reached(5, 5));
    CHECK(serial_reached(6, 5));
    CHECK_FALSE(serial_reached(4, 5));
    CHECK(serial_reached(2, 0xFFFFFFF0u));         // 2 is after 0xFFFFFFF0
    CHECK_FALSE(serial_reached(0xFFFFFFF0u, 2));
    CHECK(serial_after(2, 0xFFFFFFF0u));
    CHECK_FALSE(serial_after(5, 5));
}

TEST_CASE("memblock sizes round up to the granule of their kind") {
    CHECK(round_to_granule(1, MemoryKind::Cdram) == 262144);
    CHECK(round_to_granule(262144, MemoryKind::Cdram) == 262144);
    CHECK(round_to_granule(2088960, MemoryKind::Cdram) == 2097152);   // one 960x544 display buffer
    CHECK(round_to_granule(1, MemoryKind::UncachedMain) == 4096);
    CHECK(round_to_granule(1, MemoryKind::Contiguous) == 1048576);
    CHECK(round_to_granule(0, MemoryKind::Cdram) == 0);
}

TEST_CASE("the default budget fits the 112 MiB of CDRAM and 26 MiB of contiguous memory we measured") {
    BudgetTotals totals;
    std::string err;
    const std::vector<BudgetEntry> budget = default_budget();
    REQUIRE_MESSAGE(check_budget(budget, totals, err), err);
    CHECK(totals.cdram <= kCdramBudgetBytes);
    CHECK(totals.contiguous <= kContiguousBudgetBytes);
    // parameter 16 + patcher 1+2+4 + display 6 + targets 24 + textures 48 + geometry 8 + spare depth 2.5 = 111.5 MiB
    CHECK(totals.cdram == 116916224u);
    for (const BudgetEntry& entry : budget)
        if (entry.name.find("ring") != std::string::npos) CHECK(entry.kind == kRingMemory);
    for (const BudgetEntry& entry : budget) {
        CHECK(entry.bytes == round_to_granule(entry.bytes, entry.kind));
        CHECK(std::strlen(entry.why) > 0);
    }
}

TEST_CASE("a budget over the CDRAM limit names the pool that tips it over") {
    std::vector<BudgetEntry> budget = {{"a", MemoryKind::Cdram, 100u << 20, "x"}, {"b", MemoryKind::Cdram, 20u << 20, "y"}};
    BudgetTotals totals;
    std::string err;
    CHECK_FALSE(check_budget(budget, totals, err));
    CHECK(err.find("b") != std::string::npos);
    CHECK(err.find("CDRAM") != std::string::npos);
}

TEST_CASE("a budget line has the pool, the kind and the bytes") {
    CHECK(budget_line({"texture-arena", MemoryKind::Cdram, 1024, "x"}) == "gxm memory: texture-arena cdram 1024");
}

TEST_CASE("extents are best fit and merge when freed") {
    ExtentAllocator extents(1000);
    const uint32_t a = *extents.allocate(100);
    const uint32_t b = *extents.allocate(200);
    const uint32_t c = *extents.allocate(100);
    const uint32_t d = *extents.allocate(100);
    CHECK(a == 0);
    CHECK(b == 100);
    CHECK(c == 300);
    CHECK(d == 400);
    CHECK(extents.free_bytes() == 500);
    CHECK(extents.release(b, 200));
    CHECK(extents.release(d, 100));
    // 200 free at 100, and 400 (100 freed + 500 tail) at 400: a request of 150 takes the smaller hole
    CHECK(extents.extent_count() == 2);
    CHECK(*extents.allocate(150) == 100);
    CHECK(extents.release(100, 150));
    CHECK(extents.release(c, 100));
    CHECK(extents.release(a, 100));
    CHECK(extents.extent_count() == 1);
    CHECK(extents.free_bytes() == 1000);
    CHECK(extents.largest_free() == 1000);
}

TEST_CASE("extents refuse a double free, an overlap and a zero request") {
    ExtentAllocator extents(1000);
    CHECK_FALSE(extents.allocate(0));
    CHECK_FALSE(extents.allocate(1001));
    const uint32_t a = *extents.allocate(100);
    CHECK(extents.release(a, 100));
    CHECK_FALSE(extents.release(a, 100));
    CHECK_FALSE(extents.release(990, 20));
}

TEST_CASE("fragmentation: enough free bytes in small holes do not hold a large block") {
    ExtentAllocator extents(1000);
    std::vector<uint32_t> blocks;
    for (int i = 0; i < 10; ++i) blocks.push_back(*extents.allocate(100));
    for (int i = 0; i < 10; i += 2) CHECK(extents.release(blocks[i], 100));
    CHECK(extents.free_bytes() == 500);
    CHECK(extents.largest_free() == 100);
    CHECK_FALSE(extents.allocate(200));
}

namespace {
ArenaSpec spec(uint32_t primary, uint32_t segment, uint32_t segments) {
    ArenaSpec s;
    s.name = "test";
    s.primary_kind = MemoryKind::Cdram;
    s.primary_bytes = primary;
    s.segment_bytes = segment;
    s.max_overflow_segments = segments;
    return s;
}
}  // namespace

TEST_CASE("the pool specs follow the budget: what the GPU writes is mapped read-write") {
    CHECK(texture_arena_spec().primary_bytes == kTextureArenaBytes);
    CHECK(texture_arena_spec().access == MemoryAccess::Read);
    CHECK(geometry_arena_spec().primary_kind == MemoryKind::Cdram);
    CHECK(geometry_arena_spec().primary_bytes == (8u << 20));
    CHECK(geometry_arena_spec().primary_bytes + kGeometryOverflowSegments * kGeometryOverflowSegmentBytes == (32u << 20));
    CHECK(target_arena_spec().access == MemoryAccess::ReadWrite);
    CHECK(target_arena_spec().max_overflow_segments == kTargetOverflowSegments);
    CHECK(texture_arena_spec().segments_at_start == 1);
    CHECK(geometry_arena_spec().segments_at_start == 2);
    CHECK(target_arena_spec().segments_at_start == 0);
    CHECK(target_arena_spec().primary_kind == MemoryKind::Cdram);
}

TEST_CASE("an arena aligns to its granule, writes to real memory and counts its bytes") {
    FakeMemory memory;
    GpuArena arena(memory, spec(256u << 10, 0, 0));
    std::string err;
    REQUIRE(arena.init(err));
    Allocation a, b;
    REQUIRE(arena.allocate(1, a, err));
    REQUIRE(arena.allocate(65, b, err));
    CHECK(a.bytes == 64);
    CHECK(b.bytes == 128);
    CHECK(reinterpret_cast<uintptr_t>(b.data) % 64 == 0);
    std::memset(b.data, 7, b.bytes);
    CHECK(arena.stats().live_bytes == 192);
    CHECK(arena.stats().peak_bytes == 192);
    arena.release_now(a);
    arena.release_now(b);
    CHECK(arena.stats().live_bytes == 0);
    CHECK(arena.stats().peak_bytes == 192);
}

TEST_CASE("released memory is reused only when its frame is done") {
    FakeMemory memory;
    GpuArena arena(memory, spec(256u << 10, 0, 0));
    std::string err;
    REQUIRE(arena.init(err));
    Allocation big;
    REQUIRE(arena.allocate(256u << 10, big, err));
    arena.release(big, 7);   // frame 7 may still read it
    Allocation next;
    CHECK_FALSE(arena.allocate(64, next, err));
    CHECK(err.find("test") != std::string::npos);
    CHECK(arena.waiting_can_help());
    CHECK(arena.stats().parked_bytes == 256u << 10);
    arena.retire(6);
    CHECK_FALSE(arena.allocate(64, next, err));
    arena.retire(7);
    CHECK_FALSE(arena.waiting_can_help());
    CHECK(arena.allocate(64, next, err));
    CHECK(arena.stats().parked_bytes == 0);
    CHECK(arena.stats().failures == 2);
}

TEST_CASE("a full arena takes overflow segments of the other kind, up to the cap") {
    FakeMemory memory;
    GpuArena arena(memory, spec(256u << 10, 512u << 10, 2));
    std::string err;
    REQUIRE(arena.init(err));
    Allocation primary, first, second, third;
    REQUIRE(arena.allocate(256u << 10, primary, err));
    CHECK(memory.mapped_total == 1);
    REQUIRE(arena.allocate(256u << 10, first, err));   // segment 1
    CHECK(first.segment == 1);
    CHECK(arena.stats().overflow_segments == 1);
    REQUIRE(arena.allocate(256u << 10, second, err));  // fits the rest of segment 1
    CHECK(second.segment == 1);
    REQUIRE(arena.allocate(1u << 20, third, err));     // larger than a segment: a segment of its own size
    CHECK(third.segment == 2);
    Allocation fourth;
    CHECK_FALSE(arena.allocate(512u << 10, fourth, err));
    CHECK(arena.stats().failures == 1);
}

TEST_CASE("an arena says before it maps another block, and only then") {
    FakeMemory memory;
    GpuArena arena(memory, spec(256u << 10, 512u << 10, 2));
    std::string err;
    REQUIRE(arena.init(err));
    std::vector<uint32_t> mapped_at;   // blocks mapped when the arena said it would grow
    arena.set_before_growth([&] { mapped_at.push_back(memory.mapped_total); });
    Allocation primary, first, second;
    REQUIRE(arena.allocate(256u << 10, primary, err));
    CHECK(mapped_at.empty());
    REQUIRE(arena.allocate(256u << 10, first, err));
    REQUIRE(arena.allocate(256u << 10, second, err));
    CHECK(mapped_at == std::vector<uint32_t>{1});
}

TEST_CASE("an arena refused a block asks for one again only after something was released") {
    FakeMemory memory;
    memory.main_left = 0;
    GpuArena arena(memory, spec(256u << 10, 512u << 10, 2));
    std::string err;
    REQUIRE(arena.init(err));
    int asked = 0;   // each time the render thread has to be idle
    arena.set_before_growth([&] { ++asked; });
    Allocation first, second;
    REQUIRE(arena.allocate(256u << 10, first, err));
    for (int i = 0; i < 3; ++i) CHECK_FALSE(arena.allocate(256u << 10, second, err));
    CHECK(asked == 1);
    CHECK(err.find("no room for") != std::string::npos);

    memory.main_left = 1u << 20;
    arena.release_now(first);
    REQUIRE(arena.allocate(256u << 10, first, err));   // in the first block again
    REQUIRE(arena.allocate(256u << 10, second, err));
    CHECK(second.segment == 1);
    CHECK(asked == 2);
}

TEST_CASE("overflow segments of the start are mapped by init, count as overflow and are used without growing") {
    FakeMemory memory;
    ArenaSpec s = spec(256u << 10, 512u << 10, 2);
    s.segments_at_start = 1;
    GpuArena arena(memory, s);
    std::string err;
    REQUIRE(arena.init(err));
    CHECK(memory.mapped_total == 2);
    CHECK(arena.stats().overflow_segments == 1);
    std::vector<uint32_t> mapped_at;
    arena.set_before_growth([&] { mapped_at.push_back(memory.mapped_total); });
    Allocation primary, first, second;
    REQUIRE(arena.allocate(256u << 10, primary, err));
    CHECK(primary.segment == 0);   // the first block fills first
    REQUIRE(arena.allocate(512u << 10, first, err));
    CHECK(first.segment == 1);
    CHECK(mapped_at.empty());
    REQUIRE(arena.allocate(512u << 10, second, err));   // the last segment the cap allows
    CHECK(mapped_at == std::vector<uint32_t>{2});
    CHECK_FALSE(arena.allocate(512u << 10, second, err));
}

TEST_CASE("an arena starts without the overflow segments that memory has no room for") {
    FakeMemory memory;
    memory.main_left = 512u << 10;
    ArenaSpec s = spec(256u << 10, 512u << 10, 3);
    s.segments_at_start = 2;
    GpuArena arena(memory, s);
    std::string err;
    CHECK(arena.init(err));
    CHECK(arena.stats().overflow_segments == 1);
}

TEST_CASE("an arena whose memory is not there says so") {
    FakeMemory memory;
    memory.cdram_left = 0;
    GpuArena arena(memory, spec(256u << 10, 0, 0));
    std::string err;
    CHECK_FALSE(arena.init(err));
    CHECK(err.find("cdram") != std::string::npos);
}

TEST_CASE("an arena unmaps every block it mapped") {
    FakeMemory memory;
    std::string err;
    {
        GpuArena arena(memory, spec(256u << 10, 256u << 10, 1));
        REQUIRE(arena.init(err));
        Allocation a, b;
        REQUIRE(arena.allocate(256u << 10, a, err));
        REQUIRE(arena.allocate(256u << 10, b, err));
        CHECK(memory.live_blocks == 2);
    }
    CHECK(memory.live_blocks == 0);
}
