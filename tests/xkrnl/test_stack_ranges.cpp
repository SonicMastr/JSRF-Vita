// Spec M4b-D12: the kernel's list of every guest thread's host stack range, for the lockstep hash.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>

#include "kernel_fixture.h"
#include "stack_ranges.h"

using namespace xkrnl;

TEST_CASE("StackRanges lists ranges by thread id, keeps exited ones, and the newest wins an overlap") {
    detail::StackRanges ranges;
    CHECK(ranges.snapshot().empty());
    ranges.record(7, 0x0B000000, 0x0B100000);
    ranges.record(3, 0x0C000000, 0x0C040000);
    ranges.record(9, 0x0D000000, 0x0D001000);
    std::vector<StackRange> all = ranges.snapshot();
    REQUIRE(all.size() == 3);
    CHECK(all[0].id == 7);   // in address order of the range
    CHECK(all[1].id == 3);
    CHECK(all[2].id == 9);
    CHECK(all[0].low == 0x0B000000);
    CHECK(all[0].high == 0x0B100000);

    // An address reused by a later thread: the old range that it overlaps goes, the other ranges stay.
    ranges.record(11, 0x0B0F0000, 0x0B1F0000);
    all = ranges.snapshot();
    REQUIRE(all.size() == 3);
    CHECK(all[0].id == 11);
    CHECK(all[1].id == 3);
    CHECK(all[2].id == 9);

    // Touching ranges do not overlap ([low, high) is half open).
    ranges.record(12, 0x0D001000, 0x0D002000);
    CHECK(ranges.snapshot().size() == 4);
    // An empty range is not recorded.
    ranges.record(13, 0x0E000000, 0x0E000000);
    CHECK(ranges.snapshot().size() == 4);
}

namespace {

std::atomic<uint32_t> g_local_a{0};
std::atomic<uint32_t> g_local_b{0};
std::atomic<bool> g_let_a_end{false};
// Lets thread A end when a failed REQUIRE unwinds the test (~Kernel waits for guest threads).
struct LetAEnd {
    ~LetAEnd() { g_let_a_end = true; }
};

// Thread A stays alive until thread B has run, so the OS cannot give B the stack A is still using.
void XBOXAPI note_local_a(PVOID) {
    int local = 0;
    g_local_a = uint32_t(reinterpret_cast<uintptr_t>(&local));
    while (!g_let_a_end) xplat_sleep_ns(1'000'000);
}
void XBOXAPI note_local_b(PVOID) {
    int local = 0;
    g_local_b = uint32_t(reinterpret_cast<uintptr_t>(&local));
}

}  // namespace

TEST_CASE("Kernel::guest_stack_ranges lists a range per guest thread, with its id, also after the thread exited") {
    KernelFixture f;
    HANDLE thread_a = 0, thread_b = 0, id_a = 0, id_b = 0;
    g_let_a_end = false;
    LetAEnd let_a_end;
    REQUIRE(PsCreateSystemThreadEx(g(&thread_a), 0, 0x40000, 0, g(&id_a), test_support::routine<&note_local_a>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds;
    five_seconds.QuadPart = -5000 * 10000LL;
    REQUIRE(PsCreateSystemThreadEx(g(&thread_b), 0, 0x40000, 0, g(&id_b), test_support::routine<&note_local_b>(), 0, FALSE, FALSE, 0) ==
            STATUS_SUCCESS);
    REQUIRE(NtWaitForSingleObject(thread_b, FALSE, g(&five_seconds)) == STATUS_WAIT_0);
    g_let_a_end = true;
    REQUIRE(NtWaitForSingleObject(thread_a, FALSE, g(&five_seconds)) == STATUS_WAIT_0);

    const std::vector<StackRange> ranges = f.kernel->guest_stack_ranges();
    if (sizeof(void*) > 4) {
        CHECK(ranges.empty());   // the host's stack addresses do not fit 32 bits (xplat_thread_stack_range says 0)
    } else {
        REQUIRE(ranges.size() == 2);   // both threads have exited, and both stay listed
        const auto find = [&ranges](uint32_t id) -> const StackRange* {
            for (const StackRange& r : ranges)
                if (r.id == id) return &r;
            return nullptr;
        };
        const StackRange* a = find(uint32_t(uintptr_t(id_a)));
        const StackRange* b = find(uint32_t(uintptr_t(id_b)));
        REQUIRE(a != nullptr);
        REQUIRE(b != nullptr);
        CHECK(a->id != b->id);
        CHECK(a->low < a->high);
        CHECK(g_local_a >= a->low);
        CHECK(g_local_a < a->high);
        CHECK(g_local_b >= b->low);
        CHECK(g_local_b < b->high);
    }
    NtClose(thread_a);
    NtClose(thread_b);
}

namespace {
std::atomic<uint32_t> g_stack_low{0};
std::atomic<uint32_t> g_stack_high{0};
void XBOXAPI note_stack_range(PVOID) {
    uint32_t low = 0, high = 0;
    if (xplat_thread_stack_range(&low, &high)) {
        g_stack_low = low;
        g_stack_high = high;
    }
}
}  // namespace

TEST_CASE("a native host's guest threads get at least its host stack size, whatever stack the guest asks for") {
    // Spec M14-D8: on jsrf-native a guest thread's one host stack holds the translation's frames and all host code, so
    // it gets Config::host_thread_stack_bytes (1 MB there) even when the guest asks for less; the guest stack's own
    // size (its arena block) is unchanged.
    KernelFixture f({}, false, 0, test_support::GuestLayout::Block, false, 0x100000);
    g_stack_low = 0;
    g_stack_high = 0;
    HANDLE thread = 0;
    REQUIRE(PsCreateSystemThreadEx(g(&thread), 0, 0x4000, 0, nullptr, test_support::routine<&note_stack_range>(), 0,
                                   FALSE, FALSE, 0) == STATUS_SUCCESS);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, nullptr) == STATUS_SUCCESS);
    CHECK(NtClose(thread) == STATUS_SUCCESS);
    if (g_stack_high == 0) {
        MESSAGE("this platform cannot report a thread's stack range (a 64-bit process); skipping the size check");
        return;
    }
    CHECK(g_stack_high - g_stack_low >= 0x100000u);
}
