// rhi::FrameList recording and validation (spec M3a §4.2).
#include <doctest/doctest.h>
#include "frame_arena_bytes.h"
#include <rhi/arena_stats.h>
#include <rhi/rhi.h>
#include <algorithm>
#include <stdexcept>
#include "arena_reserve.h"

namespace {

struct ArenaBudget {
    size_t live = 0;
    size_t limit = 12u << 20;
};

template <typename T>
struct BoundedArenaAllocator {
    using value_type = T;
    ArenaBudget* budget;
    explicit BoundedArenaAllocator(ArenaBudget* state) : budget(state) {}
    template <typename U>
    BoundedArenaAllocator(const BoundedArenaAllocator<U>& other) : budget(other.budget) {}
    T* allocate(size_t count) {
        if (count > (budget->limit - budget->live) / sizeof(T)) throw std::bad_alloc();
        const size_t bytes = count * sizeof(T);
        auto* result = static_cast<T*>(::operator new(bytes));
        budget->live += bytes;
        return result;
    }
    void deallocate(T* bytes, size_t count) {
        budget->live -= count * sizeof(T);
        ::operator delete(bytes);
    }
    template <typename U>
    bool operator==(const BoundedArenaAllocator<U>& other) const { return budget == other.budget; }
    template <typename U>
    bool operator!=(const BoundedArenaAllocator<U>& other) const { return !(*this == other); }
};

rhi::FrameList one_cleared_frame(uint64_t n, float red) {
    rhi::FrameList f;
    f.begin_frame(n);
    rhi::ClearOp clear;
    clear.color = true;
    clear.rgba[0] = red;
    f.begin_pass(rhi::Target::Backbuffer, clear);
    f.end_pass();
    f.present();
    return f;
}

}  // namespace

TEST_CASE("frame arena reservation releases cleared storage before a larger allocation") {
    ArenaBudget budget;
    std::vector<uint8_t, BoundedArenaAllocator<uint8_t>> arena{BoundedArenaAllocator<uint8_t>{&budget}};
    arena.resize(8u << 20, 0x73);
    SUBCASE("cleared recording can grow within one arena's budget") {
        arena.clear();
        REQUIRE_NOTHROW(rhi::detail::reserve_frame_arena(arena, 9u << 20));
        CHECK(arena.empty());
        CHECK(arena.capacity() >= (9u << 20));
        CHECK(budget.live <= budget.limit);
    }
    SUBCASE("recorded bytes survive a failed larger reservation") {
        CHECK_THROWS_AS(rhi::detail::reserve_frame_arena(arena, 9u << 20), std::bad_alloc);
        CHECK(arena.size() == (8u << 20));
        CHECK(arena.front() == 0x73);
        CHECK(arena.back() == 0x73);
    }
    SUBCASE("oversized hints leave cleared storage available") {
        arena.clear();
        const auto* bytes = arena.data();
        CHECK_THROWS_AS(rhi::detail::reserve_frame_arena(arena, SIZE_MAX), std::length_error);
        CHECK(arena.data() == bytes);
        CHECK(arena.capacity() == (8u << 20));
    }
    SUBCASE("a fitting hint keeps existing storage") {
        arena.clear();
        const auto* bytes = arena.data();
        rhi::detail::reserve_frame_arena(arena, (8u << 20) - 128);
        CHECK(arena.data() == bytes);
        CHECK(arena.capacity() == (8u << 20));
    }
}

TEST_CASE("FrameList growth preserves bytes within the Vita title heap budget") {
    // Representative of the observed title failure: an arena near 21 MiB plus other live host allocations.
    // During vector growth both the old and replacement buffers must fit (M15 memory note).
    constexpr size_t arena_bytes = 21u << 20;
    constexpr size_t other_bytes = 4u << 20;
    constexpr size_t heap_bytes = 64u << 20;
    rhi::FrameList frame;
    frame.reserve(arena_bytes, 0);
    const auto first = frame.allocate(arena_bytes);
    frame.arena_bytes(first)[0] = 0x31;
    frame.arena_bytes(first)[arena_bytes - 1] = 0x72;
    const size_t old_capacity = frame.arena().capacity();
    const auto next = frame.allocate(4096);
    CHECK(old_capacity + frame.arena().capacity() + other_bytes <= heap_bytes);
    CHECK(next.offset == arena_bytes);
    CHECK(next.size == 4096);
    CHECK(frame.arena_bytes(first)[0] == 0x31);
    CHECK(frame.arena_bytes(first)[arena_bytes - 1] == 0x72);
    CHECK(frame.arena().size() == arena_bytes + 4096);
    CHECK_THROWS_AS(frame.allocate(SIZE_MAX), std::length_error);
    CHECK(frame.arena().size() == arena_bytes + 4096);
}

TEST_CASE("FrameList append owns exact bytes through alignment, growth and allocation") {
    rhi::FrameList frame;
    std::vector<uint8_t> expected;
    for (const size_t size : {size_t(1), size_t(3), size_t(4), size_t(5), size_t(511), size_t(1u << 20)}) {
        std::vector<uint8_t> source(size);
        for (size_t i = 0; i < size; ++i) source[i] = uint8_t(i * 37 + 19);
        const size_t offset = (expected.size() + 3) & ~size_t(3);
        expected.resize(offset, 0);
        expected.insert(expected.end(), source.begin(), source.end());
        const auto copied = frame.append(source.data(), source.size());
        CHECK(copied.offset == offset);
        CHECK(copied.size == size);
        CHECK(test_support::arena_bytes(frame) == expected);
        std::fill(source.begin(), source.end(), 0xA7);
        CHECK(test_support::arena_bytes(frame) == expected);
    }
    const auto zero = frame.append(nullptr, 0);
    CHECK(zero.offset == 0);
    CHECK(zero.size == 0);
    CHECK(test_support::arena_bytes(frame) == expected);
    CHECK_THROWS_AS(frame.append(nullptr, SIZE_MAX), std::length_error);
    CHECK(test_support::arena_bytes(frame) == expected);
    const size_t offset = (expected.size() + 3) & ~size_t(3);
    const auto blank = frame.allocate(17);
    expected.resize(offset + 17, 0);
    CHECK(blank.offset == offset);
    CHECK(blank.size == 17);
    CHECK(test_support::arena_bytes(frame) == expected);
}

TEST_CASE("FrameList append copies an owned arena slice across growth") {
    rhi::FrameList frame;
    SUBCASE("existing capacity") { frame.reserve(1u << 16, 0); }
    SUBCASE("capacity must grow") {}
    std::vector<uint8_t> source(1u << 15);
    for (size_t i = 0; i < source.size(); ++i) source[i] = uint8_t(i * 29 + 7);
    const auto original = frame.append(source.data(), source.size());
    const auto copied = frame.append(frame.arena_bytes(original), source.size());
    REQUIRE(copied.size == source.size());
    CHECK(std::equal(source.begin(), source.end(), frame.arena_bytes(copied)));
    CHECK(std::equal(source.begin(), source.end(), frame.arena_bytes(original)));
}

TEST_CASE("FrameList records commands, passes and their clears in order") {
    const rhi::FrameList f = one_cleared_frame(7, 0.5f);
    using C = rhi::Command;
    CHECK(f.commands() == std::vector<C>{C::BeginFrame, C::BeginPass, C::EndPass, C::Present});
    CHECK(f.frame_number() == 7);
    REQUIRE(f.pass_count() == 1);
    CHECK(f.pass_target(0) == rhi::Target::Backbuffer);
    CHECK(f.pass_clear(0).color);
    CHECK(f.pass_clear(0).rgba[0] == 0.5f);
    CHECK(rhi::validate(f).empty());
}

TEST_CASE("validate names the first broken rule") {
    SUBCASE("empty") { CHECK(rhi::validate(rhi::FrameList{}) == "a frame must start with BeginFrame"); }
    SUBCASE("no BeginFrame") {
        rhi::FrameList f;
        f.present();
        CHECK(rhi::validate(f) == "a frame must start with BeginFrame");
    }
    SUBCASE("unbalanced pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.present();
        CHECK(rhi::validate(f) == "Present inside a pass");
    }
    SUBCASE("nested pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_pass(rhi::Target::Backbuffer, {});
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "BeginPass inside a pass");
    }
    SUBCASE("EndPass without a pass") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.end_pass();
        CHECK(rhi::validate(f) == "EndPass without BeginPass");
    }
    SUBCASE("two presents") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.present();
        CHECK(rhi::validate(f) == "more than one Present");
    }
    SUBCASE("command after present") {
        rhi::FrameList f = one_cleared_frame(1, 0);
        f.begin_pass(rhi::Target::Backbuffer, {});
        CHECK(rhi::validate(f) == "a command after Present");
    }
    SUBCASE("no present") {
        rhi::FrameList f;
        f.begin_frame(1);
        CHECK(rhi::validate(f) == "a frame must end with Present");
    }
    SUBCASE("second BeginFrame") {
        rhi::FrameList f;
        f.begin_frame(1);
        f.begin_frame(2);
        CHECK(rhi::validate(f) == "BeginFrame after the start");
    }
}

TEST_CASE("frame arena reservations are counted: fresh allocations, and regrowths where old and new storage coexist") {
    rhi::reset_arena_stats();
    std::vector<uint8_t> arena;
    rhi::detail::reserve_frame_arena(arena, 3u << 20);   // an empty arena: nothing to copy
    rhi::detail::reserve_frame_arena(arena, 2u << 20);   // already fits: no allocation
    auto stats = rhi::arena_stats();
    CHECK(stats.allocations == 1);
    CHECK(stats.fresh_allocations == 1);
    CHECK(stats.populated_regrowths == 0);
    CHECK(stats.largest_allocation == (3u << 20));
    CHECK(stats.large_allocations == 1);

    arena.resize(100);
    rhi::detail::reserve_frame_arena(arena, 5u << 20);   // holds bytes: the 3 MiB buffer lives until they are copied
    stats = rhi::arena_stats();
    CHECK(stats.allocations == 2);
    CHECK(stats.populated_regrowths == 1);
    CHECK(stats.largest_allocation == (5u << 20));
    CHECK(stats.largest_coexisting == (8u << 20));
    CHECK(stats.large_allocations == 2);
    rhi::reset_arena_stats();
    CHECK(rhi::arena_stats().allocations == 0);
}
