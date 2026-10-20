// Spec M19-D4 stage 2 task 3 (host_native/runtime/deferred_free.h): while a draw job is open, the update's frees are
// kept allocated and freed after the join; the draw thread's frees reach the heap at once.
#include <doctest/doctest.h>
#include <deferred_free.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <thread>

#include "../game/heap_fixture.h"
#include "crt/malloc.h"
#include "xapi/heap.h"

namespace {

constexpr xmem::GuestAddr kProcess = 0x00600000;
constexpr xmem::GuestAddr kParameters = 0x00230000;

struct DeferFixture : test_support::HeapFixture {
    DeferFixture() {
        for (uint32_t i = 0; i < 0x30; i += 4) at<uint32_t>(kParameters + i) = 0;
        at<uint32_t>(kParameters) = 0x30;
        REQUIRE(game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
        at<uint32_t>(game::xapi::kProcessHeap) = kProcess;
        native::install_deferred_free();
    }
    ~DeferFixture() { native::uninstall_deferred_free(); }
};

}  // namespace

TEST_CASE("M19-D4: frees during a job stay allocated until the flush, which frees them in order") {
    DeferFixture f;
    const xmem::GuestAddr a = game::crt::malloc(20);
    const xmem::GuestAddr b = game::crt::malloc(40);
    native::begin_deferring_frees();
    game::crt::free(a);
    game::crt::free(b);
    CHECK(native::deferred_free_count() == 2);
    CHECK(game::crt::msize(a) == 32u);   // both still allocated, their sizes intact
    CHECK(game::crt::msize(b) == 48u);
    // A new allocation during the job cannot take a kept block's memory.
    const xmem::GuestAddr c = game::crt::malloc(20);
    CHECK(c != a);
    CHECK(c != b);
    CHECK(native::flush_deferred_frees() == 2);
    CHECK(native::deferred_free_count() == 0);
    // Freed now: the next allocation of a's size reuses a's block, as it would have without the job.
    CHECK(game::crt::malloc(20) == a);
}

TEST_CASE("M19-D4: outside a job, and on the draw thread during one, a free reaches the heap at once") {
    DeferFixture f;
    const xmem::GuestAddr a = game::crt::malloc(20);
    game::crt::free(a);                       // no job open
    CHECK(native::deferred_free_count() == 0);
    CHECK(game::crt::malloc(20) == a);        // reused at once

    const xmem::GuestAddr b = game::crt::malloc(40);
    native::begin_deferring_frees();
    std::thread draw([b] {
        xmem::set_thread_tag(xmem::kDrawThreadTag);
        game::crt::free(b);
    });
    draw.join();
    CHECK(native::deferred_free_count() == 0);
    CHECK(native::flush_deferred_frees() == 0);
}
