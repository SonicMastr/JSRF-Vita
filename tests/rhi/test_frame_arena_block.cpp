// A FrameList bound to a block of storage it does not own (spec M17-D5a item 2; plan Task 36): on the Vita every
// recording's arena is an 8 MiB memblock the host allocated at boot, which the gxm renderer reads in place. append and
// allocate keep their contracts (4-byte aligned ranges, offsets from the arena's start); on a block, allocate writes
// nothing and padding is not zeroed (zeroing uncached memory first costs 6.8 ms a heavy frame, spikes note S6); a frame
// that would outgrow its block continues in a heap vector holding a copy of what it recorded.
#include <doctest/doctest.h>
#include <rhi/arena_stats.h>
#include <rhi/rhi.h>

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <stdexcept>
#include <utility>
#include <vector>

#include "opaque_alpha.h"
#include "rhi_test_helpers.h"

namespace {

constexpr uint8_t kFill = 0xCD;   // what the storage holds before the recording writes anything

// Storage for a block of `bytes` followed by a guard of `guard` bytes, all kFill.
struct Storage {
    std::vector<uint8_t> bytes;
    rhi::ArenaBlock block;
    Storage(size_t arena, size_t guard) : bytes(arena + guard, kFill) { block = {bytes.data(), arena, guard}; }
    bool untouched(size_t first, size_t last) const {   // [first, last) still holds kFill
        return std::all_of(bytes.begin() + std::ptrdiff_t(first), bytes.begin() + std::ptrdiff_t(last),
                           [](uint8_t b) { return b == kFill; });
    }
};

std::vector<uint8_t> pattern(size_t size, uint8_t first) {
    std::vector<uint8_t> v(size);
    std::iota(v.begin(), v.end(), first);
    return v;
}

std::vector<uint8_t> bytes_of(const rhi::FrameList& frame, rhi::ArenaRange range) {
    const rhi::ArenaView arena = frame.arena();
    return std::vector<uint8_t>(arena.begin() + range.offset, arena.begin() + range.offset + range.size);
}

}  // namespace

TEST_CASE("an ArenaView is the arena's bytes, and a vector converts to one") {
    const std::vector<uint8_t> bytes = {7, 8, 9};
    const rhi::ArenaView view(bytes);
    CHECK(view.data() == bytes.data());
    CHECK(view.size() == 3);
    CHECK(view.capacity() == bytes.capacity());
    CHECK(view.max_size() == bytes.max_size());
    CHECK_FALSE(view.empty());
    CHECK(view[1] == 8);
    CHECK(std::vector<uint8_t>(view.begin(), view.end()) == bytes);
    CHECK(rhi::ArenaView{}.empty());
    CHECK(rhi::ArenaView{}.size() == 0);
}

TEST_CASE("a recording bound to a block appends into it at 4-byte offsets and leaves padding as it was") {
    Storage storage(4096, 64);
    rhi::reset_arena_stats();
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    CHECK(frame.block().data == storage.bytes.data());
    CHECK(frame.block().bytes == 4096);
    CHECK(frame.block().guard_bytes == 64);
    CHECK(frame.arena().data() == storage.bytes.data());
    CHECK(frame.arena().capacity() == 4096);
    CHECK(frame.arena().empty());

    const std::vector<uint8_t> a = {1, 2, 3}, b = {4, 5};
    const rhi::ArenaRange ra = frame.append(a.data(), a.size());
    const rhi::ArenaRange rb = frame.append(b.data(), b.size());
    CHECK(ra.offset == 0);
    CHECK(rb.offset == 4);
    CHECK(frame.arena().size() == 6);
    CHECK(storage.bytes[0] == 1);
    CHECK(storage.bytes[2] == 3);
    CHECK(storage.bytes[3] == kFill);   // the alignment padding is not zeroed on a block
    CHECK(storage.bytes[4] == 4);
    CHECK(storage.bytes[5] == 5);
    CHECK(storage.untouched(6, storage.bytes.size()));   // the rest of the block and the guard
    CHECK_FALSE(frame.outgrew_block());
    // The block is not an allocation of the recording's: the heap counters see nothing.
    CHECK(rhi::arena_stats().allocations == 0);
}

TEST_CASE("allocate on a block returns the range and writes nothing to it") {
    Storage storage(4096, 64);
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    const std::vector<uint8_t> a = {1, 2, 3, 4, 5, 6};
    frame.append(a.data(), a.size());
    const rhi::ArenaRange r = frame.allocate(16);
    CHECK(r.offset == 8);
    CHECK(r.size == 16);
    CHECK(frame.arena_bytes(r) == storage.bytes.data() + 8);
    CHECK(frame.arena().size() == 24);
    CHECK(storage.untouched(6, storage.bytes.size()));   // padding and the range: the caller fills the range
    // An append after it lands after it, and the bytes the caller wrote stay.
    std::fill_n(frame.arena_bytes(r), 16, uint8_t(0x5A));
    const rhi::ArenaRange next = frame.append(a.data(), 1);
    CHECK(next.offset == 24);
    CHECK(storage.bytes[8] == 0x5A);
    CHECK(storage.bytes[23] == 0x5A);
}

TEST_CASE("reserve on a block keeps the block whatever it is asked for, and still reserves the draws") {
    Storage storage(4096, 64);
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    frame.reserve(64u << 20, 100);   // xd3d8's size hint may name the last frame's spill
    CHECK(frame.arena().data() == storage.bytes.data());
    CHECK(frame.arena().capacity() == 4096);
    CHECK(frame.draws().capacity() >= 100);
    frame.reserve(16, 0);
    CHECK(frame.arena().capacity() == 4096);
}

TEST_CASE("a frame that outgrows its block continues on the heap with every byte it recorded") {
    Storage storage(192, 64);
    rhi::reset_arena_stats();
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    const std::vector<uint8_t> first = pattern(100, 1), second = pattern(100, 101);
    const rhi::ArenaRange r1 = frame.append(first.data(), first.size());
    CHECK_FALSE(frame.outgrew_block());
    const rhi::ArenaRange r2 = frame.append(second.data(), second.size());   // ends at 200 > 192
    CHECK(frame.outgrew_block());
    CHECK(frame.arena().data() != storage.bytes.data());
    CHECK(frame.arena().size() == 200);
    CHECK(r2.offset == 100);
    CHECK(bytes_of(frame, r1) == first);
    CHECK(bytes_of(frame, r2) == second);
    // Nothing past the first range was written to the block, and the guard is never written.
    CHECK(storage.untouched(100, storage.bytes.size()));
    CHECK(rhi::arena_stats().allocations >= 1);   // the spill is a heap allocation, counted like any other
    // The block stays the recording's: reset brings it back.
    CHECK(frame.block().data == storage.bytes.data());

    // A self-append (a range of the arena copied again) survives the spill's move as well.
    Storage small(64, 0);
    rhi::FrameList self;
    self.bind_block(small.block);
    const std::vector<uint8_t> run = pattern(40, 9);
    const rhi::ArenaRange source = self.append(run.data(), run.size());
    const rhi::ArenaRange copy = self.append(self.arena().data() + source.offset, source.size);   // 40 + 40 > 64
    CHECK(self.outgrew_block());
    CHECK(bytes_of(self, copy) == run);
    // allocate past the block spills too; on the heap the new range is zeroed as before.
    rhi::FrameList alloc;
    Storage room(32, 0);
    alloc.bind_block(room.block);
    alloc.append(run.data(), 30);
    const rhi::ArenaRange zeroed = alloc.allocate(8);
    CHECK(alloc.outgrew_block());
    CHECK(bytes_of(alloc, zeroed) == std::vector<uint8_t>(8, 0));
    CHECK(bytes_of(alloc, rhi::ArenaRange{0, 30}) == std::vector<uint8_t>(run.begin(), run.begin() + 30));
}

TEST_CASE("reset keeps the block, frees a spill, and the next frame records into the block again") {
    Storage storage(64, 64);
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    const std::vector<uint8_t> big = pattern(100, 1);
    frame.append(big.data(), big.size());
    REQUIRE(frame.outgrew_block());
    frame.reset();
    CHECK_FALSE(frame.outgrew_block());
    CHECK(frame.arena().empty());
    CHECK(frame.arena().data() == storage.bytes.data());
    CHECK(frame.arena().capacity() == 64);
    CHECK(frame.block().data == storage.bytes.data());
    const std::vector<uint8_t> small = {42, 43};
    const rhi::ArenaRange r = frame.append(small.data(), small.size());
    CHECK(r.offset == 0);
    CHECK(storage.bytes[0] == 42);
    CHECK(storage.bytes[1] == 43);
}

TEST_CASE("bind_block takes only an empty recording") {
    Storage storage(64, 0);
    rhi::FrameList frame;
    const uint8_t byte = 1;
    frame.append(&byte, 1);
    CHECK_THROWS_AS(frame.bind_block(storage.block), std::logic_error);
    frame.reset();
    frame.bind_block(storage.block);   // a reset recording may be bound, whatever heap capacity it had
    CHECK(frame.arena().data() == storage.bytes.data());
}

TEST_CASE("a moved recording takes its block with it; a copied one owns its bytes on the heap") {
    Storage storage(256, 0);
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    frame.begin_frame(7);
    const std::vector<uint8_t> run = pattern(20, 3);
    const rhi::ArenaRange r = frame.append(run.data(), run.size());

    rhi::FrameList moved = std::move(frame);
    CHECK(moved.block().data == storage.bytes.data());
    CHECK(moved.arena().data() == storage.bytes.data());
    CHECK(moved.frame_number() == 7);
    CHECK(bytes_of(moved, r) == run);
    CHECK(frame.block().data == nullptr);   // NOLINT(bugprone-use-after-move): the source lets go of the block
    CHECK(frame.arena().empty());

    const rhi::FrameList copy = moved;
    CHECK(copy.block().data == nullptr);
    CHECK(copy.arena().data() != storage.bytes.data());
    CHECK(bytes_of(copy, r) == run);
    CHECK(copy.frame_number() == 7);

    rhi::FrameList assigned;
    assigned = moved;
    CHECK(assigned.block().data == nullptr);
    CHECK(bytes_of(assigned, r) == run);

    rhi::FrameList target;
    target = std::move(moved);
    CHECK(target.block().data == storage.bytes.data());
    CHECK(moved.block().data == nullptr);   // NOLINT(bugprone-use-after-move)
}

TEST_CASE("absorb_resources into a bound frame within the queue's limits stays in the block") {
    Storage storage(4096, 64);
    rhi::FrameList next;
    next.bind_block(storage.block);
    next.begin_frame(2);
    next.present();

    rhi::FrameList dropped;
    dropped.begin_frame(1);
    dropped.begin_pass(rhi::Target{11, 0}, {});
    dropped.draw(rhi_test::color_draw(dropped, std::vector<rhi_test::ColorVertex>(30)));   // 960 bytes
    dropped.end_pass();
    dropped.present();

    rhi::AbsorbLimits limits;
    limits.arena_bytes = next.arena().capacity();
    const rhi::AbsorbResult r = next.absorb_resources(std::move(dropped), limits);
    CHECK(r.passes_moved == 1);
    CHECK_FALSE(next.outgrew_block());
    CHECK(next.arena().data() == storage.bytes.data());
    CHECK(next.arena().size() == 960);
    CHECK(rhi::validate(next) == "");
}

TEST_CASE("the readers of the arena take the view") {
    // The opaque-alpha certificate's vertex half reads the arena through the view (GLES2 and gxm key derivation).
    Storage storage(256, 0);
    rhi::FrameList frame;
    frame.bind_block(storage.block);
    rhi::DrawCall draw = rhi_test::color_draw(frame, rhi_test::full_screen_triangle(1, 1, 1, 1));
    // A pre-transformed draw is not the certificate's material, so it answers false having read nothing.
    CHECK_FALSE(rhi::detail::opaque_stage_vertices(frame.arena(), draw));
    const std::vector<uint8_t> heap(96, 0);
    CHECK_FALSE(rhi::detail::opaque_stage_vertices(heap, draw));   // a vector still converts
}
