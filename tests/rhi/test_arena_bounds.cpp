// The bound on a frame's storage (docs/superpowers/notes/2026-10-17-arena-fragmentation.md): a FrameQueue with a
// FrameReservation gives every recording one fixed arena and draw vector, and a dropped frame's passes on target
// textures move only into room the receiving frame already has.
#include <doctest/doctest.h>
#include <rhi/arena_stats.h>
#include <rhi/rhi.h>

#include <algorithm>
#include <stdexcept>
#include <vector>

#include "rhi_test_helpers.h"

namespace {

constexpr size_t kVertexBytes = sizeof(rhi_test::ColorVertex);   // 32

std::vector<rhi_test::ColorVertex> vertices(size_t count) {
    return std::vector<rhi_test::ColorVertex>(count);
}

// Adds a pass on target texture `color` that draws `count` vertices (32 bytes each) into `f`.
void add_target_pass(rhi::FrameList& f, rhi::TextureId color, size_t count) {
    f.begin_pass(rhi::Target{color, 0}, {});
    f.draw(rhi_test::color_draw(f, vertices(count)));
    f.end_pass();
}

// A dropped frame whose target passes, oldest first, draw 960 bytes each (30 vertices) into targets 11, 12 and 13.
rhi::FrameList dropped_with_three_target_passes() {
    rhi::FrameList f;
    f.begin_frame(1);
    for (rhi::TextureId id : {11u, 12u, 13u}) add_target_pass(f, id, 30);
    f.present();
    return f;
}

rhi::FrameList empty_frame(uint64_t number) {
    rhi::FrameList f;
    f.begin_frame(number);
    f.present();
    return f;
}

std::vector<rhi::TextureId> pass_colors(const rhi::FrameList& f) {
    std::vector<rhi::TextureId> colors;
    for (size_t i = 0; i < f.pass_count(); ++i) colors.push_back(f.pass_target(i).color);
    return colors;
}

}  // namespace

TEST_CASE("absorb_resources without limits moves every target pass, as before") {
    rhi::reset_arena_stats();
    rhi::FrameList next = empty_frame(2);
    const rhi::AbsorbResult r = next.absorb_resources(dropped_with_three_target_passes());
    CHECK(r.passes_moved == 3);
    CHECK(r.passes_discarded == 0);
    CHECK(pass_colors(next) == std::vector<rhi::TextureId>{11, 12, 13});
    CHECK(next.draws().size() == 3);
    CHECK(rhi::validate(next) == "");
    CHECK(rhi::arena_stats().absorbed_frames == 1);
    CHECK(rhi::arena_stats().absorbed_passes == 3);
}

TEST_CASE("absorb_resources keeps the newest target passes that fit the arena limit and counts the rest") {
    rhi::reset_arena_stats();
    rhi::FrameList next = empty_frame(2);
    next.reserve(2100, 3);   // room for two 960-byte passes (and the alignment), not for three
    const uint8_t* storage = next.arena().data();
    const size_t capacity = next.arena().capacity();
    rhi::AbsorbLimits limits;
    limits.arena_bytes = capacity;
    REQUIRE(capacity >= 2100);
    REQUIRE(capacity < 3 * 960 + 3);
    const rhi::AbsorbResult r = next.absorb_resources(dropped_with_three_target_passes(), limits);
    CHECK(r.passes_moved == 2);
    CHECK(r.passes_discarded == 1);
    CHECK(r.bytes_moved == 2 * 960);
    CHECK(r.bytes_discarded == 960);
    CHECK(pass_colors(next) == std::vector<rhi::TextureId>{12, 13});   // the oldest, 11, is the one discarded
    CHECK(next.draws().size() == 2);
    CHECK(next.arena().capacity() == capacity);   // never regrown
    CHECK(next.arena().data() == storage);
    CHECK(next.arena().size() <= capacity);
    CHECK(rhi::validate(next) == "");
    const rhi::ArenaStats stats = rhi::arena_stats();
    CHECK(stats.absorbed_passes == 2);
    CHECK(stats.discarded_passes == 1);
    CHECK(stats.discarded_bytes == 960);
}

TEST_CASE("absorb_resources discards every pass older than one that does not fit") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    add_target_pass(dropped, 21, 3);     // oldest: small (96 bytes)
    add_target_pass(dropped, 22, 99);   // 3168 bytes: does not fit
    add_target_pass(dropped, 23, 3);     // newest: small
    dropped.present();
    rhi::FrameList next = empty_frame(2);
    next.reserve(200, 3);
    rhi::AbsorbLimits limits;
    limits.arena_bytes = next.arena().capacity();
    REQUIRE(limits.arena_bytes < 3168);
    const rhi::AbsorbResult r = next.absorb_resources(std::move(dropped), limits);
    // The newest (96 bytes) fits. The big one does not, and the oldest small one goes with it: passes are kept as a run
    // of the newest, never with a gap, since a pass drawn over something that was discarded is no more right than
    // one that is missing.
    CHECK(r.passes_moved == 1);
    CHECK(r.passes_discarded == 2);
    CHECK(pass_colors(next) == std::vector<rhi::TextureId>{23});
}

TEST_CASE("absorb_resources limits the draw records too") {
    rhi::FrameList next = empty_frame(2);
    next.reserve(1u << 20, 2);
    rhi::AbsorbLimits limits;
    limits.draws = 2;
    const rhi::AbsorbResult r = next.absorb_resources(dropped_with_three_target_passes(), limits);
    CHECK(r.passes_moved == 2);
    CHECK(r.passes_discarded == 1);
    CHECK(pass_colors(next) == std::vector<rhi::TextureId>{12, 13});
}

TEST_CASE("absorb_resources moves texture commands whatever the limits (ruling R4)") {
    rhi::FrameList dropped;
    dropped.begin_frame(1);
    const uint8_t pixels[4] = {1, 2, 3, 4};
    dropped.create_texture(7, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 1, 1, 1});
    dropped.update_texture(7, 0, pixels, sizeof pixels);   // owned storage, no arena bytes
    dropped.destroy_texture(3);
    add_target_pass(dropped, 11, 3);
    dropped.present();
    rhi::FrameList next = empty_frame(2);
    rhi::AbsorbLimits none;
    none.arena_bytes = 0;
    none.draws = 0;
    const rhi::AbsorbResult r = next.absorb_resources(std::move(dropped), none);
    CHECK(r.passes_moved == 0);
    CHECK(r.passes_discarded == 1);
    using C = rhi::Command;
    CHECK(next.commands() == std::vector<C>{C::BeginFrame, C::CreateTexture, C::UpdateTexture, C::DestroyTexture,
                                            C::Present});
    REQUIRE(next.texture_updates().size() == 1);
    CHECK(next.texture_bytes(next.texture_updates()[0])[3] == 4);
    CHECK(next.texture_destroys() == std::vector<rhi::TextureId>{3});
    CHECK(next.arena().empty());
}

TEST_CASE("absorb_resources copies a legacy arena update even when no room is left, and the update uses up room") {
    const uint8_t texels[16] = {1};
    auto dropped_with_update = [&](uint64_t number, rhi::TextureId texture, rhi::TextureId target) {
        rhi::FrameList f;
        f.begin_frame(number);
        f.create_texture(texture, rhi::TextureDesc{rhi::TextureFormat::RGBA8, 2, 2, 1});
        f.update_texture(texture, 0, f.append(texels, sizeof texels));
        add_target_pass(f, target, 3);   // 96 bytes of vertices
        f.present();
        return f;
    };
    // 160 bytes of room: the 16 legacy bytes leave 144, so the 96-byte pass fits.
    rhi::FrameList roomy = empty_frame(2);
    roomy.reserve(160, 1);
    rhi::AbsorbLimits limits;
    limits.arena_bytes = roomy.arena().capacity();
    REQUIRE(limits.arena_bytes == 160);
    CHECK(roomy.absorb_resources(dropped_with_update(1, 7, 11), limits).passes_moved == 1);

    // 100 bytes of room would leave 84 after the update: the pass is discarded but the update is still copied.
    rhi::FrameList tight = empty_frame(3);
    tight.reserve(100, 1);
    limits.arena_bytes = tight.arena().capacity();
    const rhi::AbsorbResult r = tight.absorb_resources(dropped_with_update(4, 8, 12), limits);
    CHECK(r.passes_moved == 0);
    CHECK(r.passes_discarded == 1);
    REQUIRE(tight.texture_updates().size() == 1);
    CHECK(tight.texture_bytes(tight.texture_updates()[0])[0] == 1);
}

TEST_CASE("a reserved FrameQueue gives every fresh recording the same fixed storage") {
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{1u << 20, 64});
    for (int i = 0; i < 3; ++i) {
        rhi::FrameList f = queue.acquire_frame();
        CHECK(f.arena().capacity() == (1u << 20));
        CHECK(f.draws().capacity() >= 64);
        CHECK(f.arena().empty());
    }
}

TEST_CASE("recordings within the reservation never allocate again as they circulate through the queue") {
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{1u << 20, 64});
    rhi::reset_arena_stats();
    rhi::FrameList held[3];
    for (auto& f : held) f = queue.acquire_frame();
    const uint64_t allocations_after_warmup = rhi::arena_stats().allocations;
    CHECK(allocations_after_warmup >= 3);
    std::vector<const uint8_t*> storage;
    for (auto& f : held) storage.push_back(f.arena().data());
    // Two of the three recordings are handed back at once, as a render thread that executed them would.
    queue.recycle_frame(std::move(held[1]));
    rhi::FrameList recording = std::move(held[0]);

    // Frames of varying size, all within 1 MiB, go through push, pop and recycle. The recordings are the only storage
    // there is, so every acquire returns one of their buffers.
    for (uint64_t n = 1; n <= 40; ++n) {
        recording.reset();
        recording.begin_frame(n);
        recording.begin_pass(rhi::Target::Backbuffer, {});
        recording.draw(rhi_test::color_draw(recording, vertices(1 + (n * 977) % 20000)));
        recording.end_pass();
        recording.present();
        queue.push(std::move(recording));
        rhi::FrameList popped;
        REQUIRE(queue.pop_wait(popped, 0));
        queue.recycle_frame(std::move(popped));
        recording = queue.acquire_frame();
        bool known = false;
        for (const uint8_t* s : storage) known = known || s == recording.arena().data();
        CHECK(known);
        CHECK(recording.arena().capacity() == (1u << 20));
    }
    CHECK(rhi::arena_stats().allocations == allocations_after_warmup);
}

TEST_CASE("a long stall cannot grow the pending frames: absorbed passes stay inside each reserved arena") {
    // The render thread holds one frame while the game keeps pushing frames that draw into a target texture; with
    // nothing popped, each push drops the oldest pending frame and moves its target pass into the next one.
    // Unbounded, those passes pile up in one frame; bounded, the arena stays as reserved and the surplus is counted.
    constexpr size_t kArenaBytes = 1u << 20;
    constexpr size_t kVerticesPerPass = 100000 / kVertexBytes;   // about 100 KB a frame
    struct Outcome {
        rhi::ArenaStats stats;
        size_t capacity = 0, size = 0;
    };
    auto stall = [&](rhi::FrameReservation reservation) {
        rhi::reset_arena_stats();
        rhi::FrameQueue queue(2, 0, reservation);
        for (uint64_t n = 1; n <= 200; ++n) {
            rhi::FrameList f = queue.acquire_frame();
            f.begin_frame(n);
            add_target_pass(f, 50, kVerticesPerPass);
            f.present();
            queue.push(std::move(f));
        }
        // The pending frames are the last two pushed; the older of them took in all the dropped ones.
        Outcome out;
        rhi::FrameList pending;
        while (queue.pop_wait(pending, 0)) {
            out.capacity = std::max(out.capacity, pending.arena().capacity());
            out.size = std::max(out.size, pending.arena().size());
        }
        out.stats = rhi::arena_stats();
        return out;
    };
    const Outcome unbounded = stall({});
    const Outcome bounded = stall({kArenaBytes, 64});
    CHECK(unbounded.size > 5 * kArenaBytes);   // the passes of about 198 dropped frames, kept: tens of MiB
    CHECK(bounded.capacity == kArenaBytes);
    CHECK(bounded.size <= kArenaBytes);
    CHECK(bounded.stats.discarded_passes > 100);
    CHECK(bounded.stats.largest_allocation <= kArenaBytes);
    CHECK(bounded.stats.populated_regrowths == 0);   // no arena ever held bytes while a bigger one was allocated
    CHECK(bounded.stats.frames_over_reservation == 0);
}

TEST_CASE("frames that outgrow the reservation are counted") {
    rhi::reset_arena_stats();
    rhi::FrameQueue queue(2, 0, rhi::FrameReservation{1u << 20, 4});
    rhi::FrameList f = queue.acquire_frame();
    f.begin_frame(1);
    add_target_pass(f, 50, (2u << 20) / kVertexBytes);
    f.present();
    queue.push(std::move(f));
    CHECK(rhi::arena_stats().frames_over_reservation == 1);
    rhi::FrameList g = queue.acquire_frame();
    g.begin_frame(2);
    g.present();
    queue.push(std::move(g));
    CHECK(rhi::arena_stats().frames_over_reservation == 1);   // an empty frame is within the reservation
}

TEST_CASE("a reserved FrameQueue keeps every returned recording and never allocates a replacement") {
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{1u << 20, 16});
    rhi::reset_arena_stats();
    rhi::FrameList first = queue.acquire_frame();
    rhi::FrameList second = queue.acquire_frame();
    rhi::FrameList executing = queue.acquire_frame();
    const uint8_t* first_storage = first.arena().data();
    const uint8_t* second_storage = second.arena().data();
    const uint64_t allocations = rhi::arena_stats().allocations;
    REQUIRE(allocations == 3);
    // Two recordings come back before either is acquired again, as when the render thread finishes two frames in a
    // row (or the queue drops one): without a reservation the smaller is freed and its allowance goes to a fresh
    // recording, which allocates.
    first.allocate(100);
    queue.recycle_frame(std::move(first));
    queue.recycle_frame(std::move(second));
    rhi::FrameList a = queue.acquire_frame();
    rhi::FrameList b = queue.acquire_frame();
    const bool both_returned = (a.arena().data() == first_storage && b.arena().data() == second_storage) ||
                               (a.arena().data() == second_storage && b.arena().data() == first_storage);
    CHECK(both_returned);
    CHECK(a.arena().capacity() == (1u << 20));
    CHECK(b.arena().capacity() == (1u << 20));
    CHECK(rhi::arena_stats().allocations == allocations);
    // With all three out the next acquisition waits for the executing frame, as before.
    queue.recycle_frame(std::move(executing));
    rhi::FrameList c = queue.acquire_frame();
    CHECK(c.arena().capacity() == (1u << 20));
    CHECK(rhi::arena_stats().allocations == allocations);
}

TEST_CASE("a reserved FrameQueue's dropped frames return to the same recordings") {
    rhi::FrameQueue queue(1, 3, rhi::FrameReservation{1u << 20, 16});
    rhi::reset_arena_stats();
    std::vector<const uint8_t*> storage;
    rhi::FrameList frames[3];
    for (auto& f : frames) {
        f = queue.acquire_frame();
        storage.push_back(f.arena().data());
    }
    const uint64_t allocations = rhi::arena_stats().allocations;
    // Pushing the second frame drops the first (the queue holds one), and the third drops the second: each dropped
    // recording comes back for the next acquisition and nothing is allocated.
    frames[0].begin_frame(1);
    frames[0].present();
    frames[1].begin_frame(2);
    frames[1].present();
    frames[2].begin_frame(3);
    frames[2].present();
    CHECK(queue.push(std::move(frames[0])) == 0);
    CHECK(queue.push(std::move(frames[1])) == 1);
    CHECK(queue.push(std::move(frames[2])) == 1);
    for (int i = 0; i < 2; ++i) {
        rhi::FrameList again = queue.acquire_frame();
        bool known = false;
        for (const uint8_t* s : storage) known = known || s == again.arena().data();
        CHECK(known);
        frames[i] = std::move(again);   // keep it out, as a recording being filled
    }
    CHECK(rhi::arena_stats().allocations == allocations);
}

// ---- blocks lent by the queue (spec M17-D5a items 1 and 2; plan Task 37) ----------------------------------------------

namespace {

// `count` blocks of `bytes` each, with a 64-byte guard after each, in storage the test owns (the Vita host's memblocks).
struct Blocks {
    std::vector<std::vector<uint8_t>> storage;
    std::vector<rhi::ArenaBlock> list;
    Blocks(size_t count, size_t bytes) {
        for (size_t i = 0; i < count; ++i) {
            storage.emplace_back(bytes + 64, uint8_t(0xCD));
            list.push_back(rhi::ArenaBlock{storage.back().data(), bytes, 64});
        }
    }
    // Which block `frame` is bound to, or -1.
    int index_of(const rhi::FrameList& frame) const {
        for (size_t i = 0; i < list.size(); ++i)
            if (frame.block().data == list[i].data) return int(i);
        return -1;
    }
};

}  // namespace

TEST_CASE("a FrameQueue lends each of its blocks to exactly one fresh recording, in order") {
    Blocks blocks(3, 4096);
    rhi::reset_arena_stats();
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{4096, 16, blocks.list});
    rhi::FrameList held[3];
    for (int i = 0; i < 3; ++i) {
        held[i] = queue.acquire_frame();
        CHECK(blocks.index_of(held[i]) == i);
        CHECK(held[i].arena().data() == blocks.list[size_t(i)].data);
        CHECK(held[i].arena().capacity() == 4096);
        CHECK(held[i].arena().empty());
        CHECK(held[i].draws().capacity() >= 16);
    }
    CHECK(rhi::arena_stats().allocations == 0);   // the blocks are the arenas: no heap arena was allocated
}

TEST_CASE("recordings come back on their blocks as they circulate, and no block is lent twice at once") {
    Blocks blocks(3, 8192);
    rhi::FrameQueue queue(2, 3, rhi::FrameReservation{8192, 16, blocks.list});
    rhi::FrameList recording = queue.acquire_frame();   // the game thread's
    rhi::FrameList queued = queue.acquire_frame();      // one more in flight
    rhi::FrameList spare = queue.acquire_frame();
    queue.recycle_frame(std::move(spare));
    for (uint64_t n = 1; n <= 30; ++n) {
        recording.begin_frame(n);
        recording.begin_pass(rhi::Target::Backbuffer, {});
        recording.draw(rhi_test::color_draw(recording, vertices(1 + n % 50)));
        recording.end_pass();
        recording.present();
        queue.push(std::move(recording));
        rhi::FrameList popped;
        REQUIRE(queue.pop_wait(popped, 0));
        CHECK(blocks.index_of(popped) >= 0);
        CHECK_FALSE(popped.outgrew_block());
        queue.recycle_frame(std::move(popped));
        recording = queue.acquire_frame();
        // The two recordings out of the queue hold two different blocks.
        CHECK(blocks.index_of(recording) >= 0);
        CHECK(blocks.index_of(recording) != blocks.index_of(queued));
    }
}

TEST_CASE("a fresh recording beyond the blocks reserves a heap arena") {
    Blocks blocks(3, 4096);
    rhi::FrameQueue queue(2, 4, rhi::FrameReservation{65536, 16, blocks.list});
    rhi::FrameList held[4];
    for (auto& f : held) f = queue.acquire_frame();
    for (int i = 0; i < 3; ++i) CHECK(blocks.index_of(held[i]) == i);
    CHECK(held[3].block().data == nullptr);
    CHECK(held[3].arena().capacity() >= 65536);
}

TEST_CASE("a dropped frame returns to the spares on its block, and its target passes move into the receiving block") {
    Blocks blocks(3, 8192);
    rhi::FrameQueue queue(1, 3, rhi::FrameReservation{8192, 16, blocks.list});
    rhi::FrameList first = queue.acquire_frame();
    rhi::FrameList second = queue.acquire_frame();
    REQUIRE(blocks.index_of(first) == 0);
    REQUIRE(blocks.index_of(second) == 1);
    first.begin_frame(1);
    add_target_pass(first, 50, 30);   // 960 bytes in block 0
    first.present();
    second.begin_frame(2);
    second.present();
    CHECK(queue.push(std::move(first)) == 0);
    CHECK(queue.push(std::move(second)) == 1);   // the queue holds one: the first is dropped, its pass moves on
    rhi::FrameList popped;
    REQUIRE(queue.pop_wait(popped, 0));
    CHECK(blocks.index_of(popped) == 1);
    CHECK(pass_colors(popped) == std::vector<rhi::TextureId>{50});
    CHECK(popped.arena().data() == blocks.list[1].data);
    CHECK(popped.arena().size() == 960);
    CHECK_FALSE(popped.outgrew_block());
    CHECK(rhi::validate(popped) == "");
    // The dropped recording is a spare again, on block 0.
    rhi::FrameList again = queue.acquire_frame();
    CHECK(blocks.index_of(again) == 0);
    CHECK(again.arena().empty());
}

TEST_CASE("a frame that outgrew its block is counted over the reservation") {
    Blocks blocks(1, 1024);
    rhi::reset_arena_stats();
    rhi::FrameQueue queue(2, 1, rhi::FrameReservation{1024, 16, blocks.list});
    rhi::FrameList f = queue.acquire_frame();
    f.begin_frame(1);
    add_target_pass(f, 50, 64);   // 2,048 bytes: more than the block
    f.present();
    CHECK(f.outgrew_block());
    queue.push(std::move(f));
    CHECK(rhi::arena_stats().frames_over_reservation == 1);
    rhi::FrameList popped;
    REQUIRE(queue.pop_wait(popped, 0));
    queue.recycle_frame(std::move(popped));
    rhi::FrameList g = queue.acquire_frame();
    CHECK(blocks.index_of(g) == 0);   // back on its block, the spill gone
    CHECK_FALSE(g.outgrew_block());
    g.begin_frame(2);
    g.present();
    queue.push(std::move(g));
    CHECK(rhi::arena_stats().frames_over_reservation == 1);
}

TEST_CASE("a FrameQueue refuses blocks without a fresh-recording budget, which would discard recordings") {
    Blocks blocks(2, 1024);
    CHECK_THROWS_AS(rhi::FrameQueue(2, 0, rhi::FrameReservation{1024, 16, blocks.list}), std::invalid_argument);
}
