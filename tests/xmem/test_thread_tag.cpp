// Spec M19-D4: xmem's thread tag, which tells decompiled code the overlapped draw thread from every other one, where a
// few guest structures exist once per thread (the matrix stack). Each thread starts at 0 and keeps its own.
#include <doctest/doctest.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <thread>

TEST_CASE("M19-D4: the thread tag starts at 0 and belongs to each thread") {
    CHECK(xmem::thread_tag() == 0);
    xmem::set_thread_tag(xmem::kDrawThreadTag);
    CHECK(xmem::thread_tag() == xmem::kDrawThreadTag);
    uint32_t other_start = 99, other_after = 99;
    std::thread other([&] {
        other_start = xmem::thread_tag();   // a new thread: 0, whatever this one holds
        xmem::set_thread_tag(7);
        other_after = xmem::thread_tag();
    });
    other.join();
    CHECK(other_start == 0);
    CHECK(other_after == 7);
    CHECK(xmem::thread_tag() == xmem::kDrawThreadTag);   // the other thread's tag did not reach this one
    xmem::set_thread_tag(0);
    CHECK(xmem::thread_tag() == 0);
}
