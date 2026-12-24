// The game thread's table of vertex buffers (spec M30-D13): which buffers are dynamic, so that their locks do not wait
// and their draws carry their bytes.
#include <stdint.h>

#include "buffers.h"
#include "doctest.h"
#include "test_engine.h"

using jet2::calls::BufferFacts;
using jet2::calls::kDynamicIdleFrames;
using jet2::calls::VertexBuffers;

namespace {

// A lock as the entry point makes it: it answers whether the game got its pointer without a wait. The buffer is one that
// may share its memory with others, unless own_memory says so.
bool lock(VertexBuffers& buffers, BufferFacts& facts, bool own_memory = false) {
    if (buffers.lock_needs_no_wait(facts, own_memory)) return true;
    buffers.locked_after_wait(facts);
    return false;
}

// A buffer the game has written, drawn and written again: dynamic.
BufferFacts* dynamic_buffer(VertexBuffers& buffers, uint32_t data) {
    BufferFacts* facts = buffers.facts(data);
    lock(buffers, *facts);
    buffers.draw_is_copied(*facts);
    lock(buffers, *facts);
    REQUIRE(facts->dynamic);
    return facts;
}

}  // namespace

TEST_CASE("buffers: the lock of a new buffer that may share its memory waits") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    CHECK_FALSE(buffers.lock_needs_no_wait(*facts, false));
}

TEST_CASE("buffers: a lock after a draw waits once, and the next one does not") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    CHECK_FALSE(lock(buffers, *facts));
    CHECK_FALSE(buffers.draw_is_copied(*facts));
    CHECK_FALSE(buffers.lock_needs_no_wait(*facts, false));
    CHECK_FALSE(facts->dynamic);
    buffers.locked_after_wait(*facts);
    CHECK(buffers.lock_needs_no_wait(*facts, false));
}

TEST_CASE("buffers: a buffer with memory of its own that no draw has named needs no wait at any lock") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    for (int i = 0; i < 3; i++) {
        buffers.next_frame();
        CHECK(lock(buffers, *facts, true));
        CHECK(facts->locked_frame == buffers.frame());
    }
    CHECK_FALSE(facts->dynamic);
    // its first draw is by reference, so the lock after it waits, once
    CHECK_FALSE(buffers.draw_is_copied(*facts));
    CHECK_FALSE(lock(buffers, *facts, true));
    CHECK(lock(buffers, *facts, true));
    CHECK(facts->dynamic);
}

TEST_CASE("buffers: a buffer with memory of its own that a higher stream named waits at every lock") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    buffers.bound_above_stream_0(*facts);
    for (int i = 0; i < 2; i++) CHECK_FALSE(lock(buffers, *facts, true));
}

TEST_CASE("buffers: a buffer that is never drawn never becomes dynamic") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    for (int i = 0; i < 3; i++) CHECK_FALSE(lock(buffers, *facts));
    CHECK_FALSE(facts->dynamic);
}

TEST_CASE("buffers: a draw from a static buffer is by reference and marks it drawn") {
    VertexBuffers buffers;
    BufferFacts* facts = buffers.facts(0x1000);
    CHECK_FALSE(facts->drawn);
    CHECK_FALSE(buffers.draw_is_copied(*facts));
    CHECK(facts->drawn);
}

TEST_CASE("buffers: a dynamic buffer is copied until it has been idle") {
    VertexBuffers buffers;
    BufferFacts* facts = dynamic_buffer(buffers, 0x1000);
    CHECK(buffers.draw_is_copied(*facts));
    for (uint32_t i = 1; i < kDynamicIdleFrames; i++) buffers.next_frame();
    CHECK(buffers.draw_is_copied(*facts));   // one frame short
    buffers.next_frame();
    CHECK_FALSE(buffers.draw_is_copied(*facts));
    CHECK_FALSE(facts->dynamic);
    CHECK(facts->drawn);
    // its next lock waits once and makes it dynamic again
    CHECK_FALSE(lock(buffers, *facts));
    CHECK(lock(buffers, *facts));
}

TEST_CASE("buffers: a lock restarts the idle time, a lock that waited included") {
    VertexBuffers buffers;
    BufferFacts* facts = dynamic_buffer(buffers, 0x1000);
    for (uint32_t i = 1; i < kDynamicIdleFrames; i++) buffers.next_frame();
    CHECK(lock(buffers, *facts));
    CHECK(facts->locked_frame == buffers.frame());
    buffers.next_frame();
    CHECK(buffers.draw_is_copied(*facts));

    BufferFacts* other = buffers.facts(0x2000);
    for (int i = 0; i < 7; i++) buffers.next_frame();
    buffers.locked_after_wait(*other);
    CHECK(other->locked_frame == buffers.frame());
}

TEST_CASE("buffers: a buffer a higher stream names is never dynamic") {
    VertexBuffers buffers;
    BufferFacts* shared = buffers.facts(0x1000);
    buffers.bound_above_stream_0(*shared);
    CHECK_FALSE(lock(buffers, *shared));
    CHECK_FALSE(buffers.draw_is_copied(*shared));
    CHECK_FALSE(lock(buffers, *shared));
    CHECK_FALSE(shared->dynamic);

    BufferFacts* dynamic = dynamic_buffer(buffers, 0x2000);
    buffers.bound_above_stream_0(*dynamic);
    CHECK_FALSE(dynamic->dynamic);
    CHECK_FALSE(lock(buffers, *dynamic));
    CHECK_FALSE(buffers.draw_is_copied(*dynamic));
    CHECK_FALSE(lock(buffers, *dynamic));
}

TEST_CASE("buffers: forgetting a buffer gives its address fresh facts and leaves the others") {
    VertexBuffers buffers;
    BufferFacts* first = dynamic_buffer(buffers, 0x1000);
    BufferFacts* second = dynamic_buffer(buffers, 0x2000);
    for (uint32_t i = 0; i < 1000; i++) buffers.facts(0x100000 + i * 16);   // the table grows
    CHECK(buffers.facts(0x1000) == first);
    buffers.forget(0x1000);
    CHECK(buffers.facts(0x2000) == second);
    CHECK(second->dynamic);
    BufferFacts* again = buffers.facts(0x1000);
    CHECK_FALSE(again->drawn);
    CHECK_FALSE(again->dynamic);
    CHECK_FALSE(again->shared);
}

TEST_CASE("buffers: many buffers asked for in turn keep their own facts, forgotten ones included") {
    VertexBuffers buffers;
    constexpr uint32_t kBuffers = 3000;   // several for every recent entry
    const auto data_of = [](uint32_t i) { return 0x04000000u + i * 0x1230u; };
    for (uint32_t i = 0; i < kBuffers; i++) buffers.facts(data_of(i))->locked_frame = i + 1;
    for (uint32_t i = 0; i < kBuffers; i += 3) buffers.forget(data_of(i));
    for (int pass = 0; pass < 2; pass++) {
        uint32_t wrong = 0;
        for (uint32_t i = 0; i < kBuffers; i++) {
            if (buffers.facts(data_of(i))->locked_frame != (i % 3 == 0 ? 0 : i + 1)) wrong++;
        }
        CHECK(wrong == 0);
    }
}

TEST_CASE("buffers: clear forgets everything and starts the frames again") {
    VertexBuffers buffers;
    dynamic_buffer(buffers, 0x1000);
    buffers.next_frame();
    buffers.clear();
    CHECK(buffers.frame() == 0);
    CHECK_FALSE(buffers.facts(0x1000)->dynamic);
}

// The recent buffers' table has 4096 slots, and 512 with JET2_M33_FACTS_TABLE=0; a run may alternate between them.
TEST_CASE("buffers: both sizes of the recent table give the same facts, and forget() empties both") {
    VertexBuffers buffers;
    constexpr uint32_t kData = 0x12340;
    BufferFacts* large = nullptr;
    {
        const test::Switched on("JET2_M33_FACTS_TABLE", "1");
        large = buffers.facts(kData);
        large->shared = true;
    }
    {
        const test::Switched off("JET2_M33_FACTS_TABLE", "0");
        CHECK(buffers.facts(kData) == large);
        buffers.forget(kData);
        CHECK_FALSE(buffers.facts(kData)->shared);
        buffers.facts(kData)->shared = true;
    }
    const test::Switched on("JET2_M33_FACTS_TABLE", "1");
    buffers.forget(kData);
    CHECK_FALSE(buffers.facts(kData)->shared);
}
