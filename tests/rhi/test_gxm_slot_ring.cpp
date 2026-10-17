// M17 Task 7: the native GXM backend's frame slots and wrap-safe serials (spec M17-D5). Portable code: no libgxm.
#include <doctest/doctest.h>

#include <array>
#include <cstdint>

#include "gxm/m17/slot_ring.h"

namespace {
namespace m17 = rhi::gxm::m17;

constexpr size_t kSlotBytes = 1024;
constexpr size_t kGuard = 16;

m17::SlotRing make_ring() {
    return m17::SlotRing({m17::Region{kSlotBytes}, m17::Region{kSlotBytes}, m17::Region{kSlotBytes}}, kGuard);
}
}  // namespace

TEST_CASE("serial_pending compares wrap-safe serials (spec M17-D5)") {
    // A serial is pending while the notification word has not reached it.
    CHECK(m17::serial_pending(4, 5));        // notified 4, scene 5 not done
    CHECK_FALSE(m17::serial_pending(5, 5));  // equal: done
    CHECK_FALSE(m17::serial_pending(6, 5));  // past: done
    // Across the 2^32 wrap: scene 2 was submitted after the counter wrapped, the notification still reads 0xFFFFFFFE.
    CHECK(m17::serial_pending(0xFFFFFFFEu, 2));
    CHECK_FALSE(m17::serial_pending(2, 0xFFFFFFFEu));     // the notification wrapped past an older serial
    CHECK_FALSE(m17::serial_pending(0xFFFFFFFFu, 0xFFFFFFFEu));
    CHECK(m17::serial_pending(0xFFFFFFFEu, 0xFFFFFFFFu));
    CHECK_FALSE(m17::serial_pending(1, 1));
    // The window is half the serial space: a serial 0x7FFFFFFF ahead is pending, one 0x7FFFFFFF behind is done.
    CHECK(m17::serial_pending(0, 0x7FFFFFFFu));
    CHECK_FALSE(m17::serial_pending(0x7FFFFFFFu, 0));
}

TEST_CASE("SlotRing reserve respects alignment and the end guard") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    auto first = ring.reserve(10, 4);
    REQUIRE(first);
    CHECK(first->slot == 0);
    CHECK(first->offset == 0);
    CHECK(first->size == 10);
    auto second = ring.reserve(100, 64);
    REQUIRE(second);
    CHECK(second->slot == 0);
    CHECK(second->offset == 64);             // 10 rounded up to the next multiple of 64
    auto third = ring.reserve(7, 16);
    REQUIRE(third);
    CHECK(third->offset == 176);             // 64 + 100 = 164, rounded up to 176
    // The slot ends in a 16-byte guard: usable bytes are 1024 - 16 = 1008.
    CHECK(ring.usable_bytes(0) == kSlotBytes - kGuard);
    CHECK(ring.guard_offset(0) == kSlotBytes - kGuard);
    auto fits_exactly = ring.reserve(1008 - 183, 1);   // the third span ended at 176 + 7 = 183
    REQUIRE(fits_exactly);
    CHECK(fits_exactly->offset == 183);
    CHECK(fits_exactly->offset + fits_exactly->size == kSlotBytes - kGuard);
    ring.end_frame();
}

TEST_CASE("SlotRing continues a frame into the next slot when the first is full") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(10);
    auto a = ring.reserve(900, 64);
    REQUIRE(a);
    CHECK(a->slot == 0);
    auto b = ring.reserve(200, 64);          // 960 + 200 > 1008: continues into slot 1
    REQUIRE(b);
    CHECK(b->slot == 1);
    CHECK(b->offset == 0);
    CHECK(ring.stats().overflows == 1);
    ring.end_frame();
    CHECK(ring.stats().peak_frame_bytes == 1100);
}

TEST_CASE("a frame spanning two slots retires both with its last scene") {
    m17::SlotRing ring = make_ring();
    // Frame 1 (last scene serial 5) spans slots 0 and 1.
    ring.begin_frame(5);
    REQUIRE(ring.reserve(900, 1));
    REQUIRE(ring.reserve(200, 1));
    ring.end_frame();
    CHECK(ring.slot_state(0) == m17::SlotState::Pending);
    CHECK(ring.slot_state(1) == m17::SlotState::Pending);
    CHECK(ring.slot_state(2) == m17::SlotState::Free);
    CHECK(ring.slot_serial(0) == 5);
    CHECK(ring.slot_serial(1) == 5);

    // Neither slot retires before the notification reaches 5.
    ring.retired(4);
    CHECK(ring.slot_state(0) == m17::SlotState::Pending);
    CHECK(ring.slot_state(1) == m17::SlotState::Pending);
    ring.retired(5);
    CHECK(ring.slot_state(0) == m17::SlotState::Free);
    CHECK(ring.slot_state(1) == m17::SlotState::Free);
}

TEST_CASE("a frame needing more than two slots fails and names its bytes") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    REQUIRE(ring.reserve(1000, 1));          // slot 0
    REQUIRE(ring.reserve(1000, 1));          // slot 1
    CHECK(ring.stats().overflows == 1);
    auto third = ring.reserve(500, 1);       // would need a third slot
    CHECK_FALSE(third);
    CHECK(ring.stats().failures == 1);
    CHECK(ring.stats().failed_bytes == 2500);        // the frame's bytes so far plus the request
    CHECK_FALSE(ring.wait_target());                  // nothing to wait for: this is a hard failure
    ring.end_frame();
}

TEST_CASE("a single reservation larger than a slot fails") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    CHECK_FALSE(ring.reserve(kSlotBytes - kGuard + 1, 1));
    CHECK(ring.stats().failures == 1);
    CHECK(ring.stats().failed_bytes == kSlotBytes - kGuard + 1);
    CHECK_FALSE(ring.wait_target());
    // A reservation of exactly the usable size fits.
    CHECK(ring.reserve(kSlotBytes - kGuard, 1));
    ring.end_frame();
}

TEST_CASE("a slot is reused only after retired() passes its serial") {
    m17::SlotRing ring = make_ring();
    for (uint32_t frame = 0; frame < 3; ++frame) {
        ring.begin_frame(10 + frame);
        auto span = ring.reserve(100, 1);
        REQUIRE(span);
        CHECK(span->slot == frame);
        ring.end_frame();
    }
    // All three slots are pending: the fourth frame must wait for the oldest.
    ring.begin_frame(13);
    CHECK_FALSE(ring.reserve(100, 1));
    REQUIRE(ring.wait_target());
    CHECK(*ring.wait_target() == 10);
    CHECK(ring.stats().failures == 0);        // blocked on a pending slot is not a failure
    CHECK(ring.stats().blocked == 1);

    // The notification reaches 10: slot 0 is free, and the retry lands there.
    ring.retired(10);
    auto retry = ring.reserve(100, 1);
    REQUIRE(retry);
    CHECK(retry->slot == 0);
    CHECK_FALSE(ring.wait_target());
    ring.end_frame();
    CHECK(ring.slot_serial(0) == 13);
    CHECK(ring.slot_state(1) == m17::SlotState::Pending);
}

TEST_CASE("wait_target names the oldest pending serial, wrap-safe") {
    m17::SlotRing ring = make_ring();
    // Serials straddle the 2^32 wrap: 0xFFFFFFFE is older than 1.
    const uint32_t serials[3] = {0xFFFFFFFEu, 0xFFFFFFFFu, 1u};
    for (unsigned i = 0; i < 3; ++i) {
        ring.begin_frame(serials[i]);
        REQUIRE(ring.reserve(10, 1));
        ring.end_frame();
    }
    ring.begin_frame(2);
    CHECK_FALSE(ring.reserve(10, 1));
    REQUIRE(ring.wait_target());
    CHECK(*ring.wait_target() == 0xFFFFFFFEu);
    ring.retired(0xFFFFFFFEu);                // frees the oldest only
    CHECK(ring.slot_state(0) == m17::SlotState::Free);
    CHECK(ring.slot_state(1) == m17::SlotState::Pending);
    CHECK(ring.slot_state(2) == m17::SlotState::Pending);
    ring.retired(1);                          // the notification wrapped: the other two are done as well
    CHECK(ring.slot_state(1) == m17::SlotState::Free);
    CHECK(ring.slot_state(2) == m17::SlotState::Free);
}

TEST_CASE("a continuation waits for the next slot to retire") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    REQUIRE(ring.reserve(500, 1));            // slot 0
    ring.end_frame();
    ring.begin_frame(2);
    REQUIRE(ring.reserve(500, 1));            // slot 1
    ring.end_frame();
    ring.begin_frame(3);
    REQUIRE(ring.reserve(900, 1));            // slot 2
    // The frame needs more: the next slot is slot 0, still pending with serial 1.
    CHECK_FALSE(ring.reserve(300, 1));
    REQUIRE(ring.wait_target());
    CHECK(*ring.wait_target() == 1);
    CHECK(ring.stats().failures == 0);
    ring.retired(1);
    auto retry = ring.reserve(300, 1);
    REQUIRE(retry);
    CHECK(retry->slot == 0);
    CHECK(ring.stats().overflows == 1);
    ring.end_frame();
    CHECK(ring.slot_serial(2) == 3);
    CHECK(ring.slot_serial(0) == 3);
}

TEST_CASE("a frame with no reservation uses no slot") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    ring.end_frame();
    for (size_t slot = 0; slot < 3; ++slot) CHECK(ring.slot_state(slot) == m17::SlotState::Free);
    ring.begin_frame(2);
    auto span = ring.reserve(8, 8);
    REQUIRE(span);
    CHECK(span->slot == 0);                   // the empty frame did not advance the ring
    ring.end_frame();
}

TEST_CASE("begin_frame closes a frame that was never ended") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(4);
    REQUIRE(ring.reserve(10, 1));
    ring.begin_frame(5);                      // implicit end_frame of serial 4
    CHECK(ring.slot_state(0) == m17::SlotState::Pending);
    CHECK(ring.slot_serial(0) == 4);
    auto span = ring.reserve(10, 1);
    REQUIRE(span);
    CHECK(span->slot == 1);
    ring.end_frame();
}

TEST_CASE("peak_frame_bytes records the largest frame") {
    m17::SlotRing ring = make_ring();
    ring.begin_frame(1);
    REQUIRE(ring.reserve(300, 1));
    ring.end_frame();
    ring.retired(1);
    ring.begin_frame(2);
    REQUIRE(ring.reserve(500, 1));
    REQUIRE(ring.reserve(100, 1));
    ring.end_frame();
    CHECK(ring.stats().peak_frame_bytes == 600);
    CHECK(ring.stats().frames == 2);
}
