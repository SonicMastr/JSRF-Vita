// The game's heap, which Jet2's crt.cpp takes its blocks from (HostLowHeapAlloc) and must tell from the C library's
// (HostOwns), and the rest of Jet2's memory names.
#include <windows.h>

#include <jet2_platform.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <thread>
#include <vector>

#include "arena.h"
#include "doctest.h"
#include "pc/os_std.h"

// As Jet2's crt.cpp, lowmem.cpp, watch.cpp and threads.cpp declare them.
extern "C" {
void HostHoldLow();
void HostLowThread(LPTHREAD_START_ROUTINE* routine, void** parameter);
void* HostLowHeapAlloc(SIZE_T bytes, void** heap);
bool HostOwns(const void* address);
extern char* g_image;
}

namespace {

bool all_zero(const void* data, size_t bytes) {
    const unsigned char* p = static_cast<const unsigned char*>(data);
    for (size_t i = 0; i < bytes; ++i)
        if (p[i]) return false;
    return true;
}

}  // namespace

TEST_CASE("the game's heap gives zeroed, aligned blocks that it owns and takes back") {
    std::vector<std::pair<unsigned char*, size_t>> blocks;
    void* heap = nullptr;
    for (size_t bytes : {0u, 1u, 24u, 4000u, 70000u, 2u << 20, 9u << 20, 100u, 3u << 20}) {
        CAPTURE(bytes);
        unsigned char* p = static_cast<unsigned char*>(HostLowHeapAlloc(bytes, &heap));
        REQUIRE(p != nullptr);
        CHECK((uintptr_t)p % 16 == 0);
        CHECK(heap != nullptr);
        CHECK(heap != GetProcessHeap());
        CHECK(all_zero(p, bytes));
        CHECK(HostOwns(p));
        CHECK(HostOwns(p + (bytes ? bytes - 1 : 0)));
        memset(p, 0x7e, bytes);
        blocks.emplace_back(p, bytes);
    }
    for (size_t i = 0; i < blocks.size(); ++i)
        for (size_t j = i + 1; j < blocks.size(); ++j)
            CHECK((blocks[i].first + blocks[i].second <= blocks[j].first ||
                   blocks[j].first + blocks[j].second <= blocks[i].first));
    for (auto& block : blocks) CHECK(HeapFree(heap, 0, block.first) == TRUE);
    CHECK_FALSE(HostOwns(blocks[6].first));  // a large block's memory goes back to the system
}

TEST_CASE("a large block is taken from the system and cleared without the heap's lock: other threads go on") {
    void* heap = nullptr;
    void* warm = HostLowHeapAlloc(64, &heap);   // a chunk with room is there
    REQUIRE(warm != nullptr);
    jet2::os::hold_block_allocs(true);
    unsigned char* large = nullptr;
    std::thread slow([&] {
        void* own = nullptr;
        large = static_cast<unsigned char*>(HostLowHeapAlloc(2u << 20, &own));
    });
    while (jet2::os::held_block_allocs() == 0) std::this_thread::yield();
    std::atomic<bool> done{false};
    std::thread other([&] {
        void* own = nullptr;
        void* small = HostLowHeapAlloc(100, &own);
        HeapFree(own, 0, small);
        done = true;
    });
    for (int tries = 0; tries < 5000 && !done; ++tries) Sleep(1);
    CHECK(done);
    jet2::os::hold_block_allocs(false);
    slow.join();
    other.join();
    REQUIRE(large != nullptr);
    CHECK(all_zero(large, 2u << 20));   // cleared before its address is given out
    HeapFree(heap, 0, large);
    HeapFree(heap, 0, warm);
}

TEST_CASE("a large block asked for as it is, is not cleared") {
    constexpr size_t kBytes = 2u << 20;
    unsigned char* unset = static_cast<unsigned char*>(jet2::alloc_unset(kBytes));
    REQUIRE(unset != nullptr);
    CHECK_FALSE(all_zero(unset, kBytes));   // the PC double leaves memory it does not clear full of 0xCD
    jet2::free_unset(unset);
}

TEST_CASE("many small blocks go beyond one chunk, and freed room is used again") {
    void* heap = nullptr;
    std::vector<void*> blocks;
    for (int i = 0; i < 300; ++i) {
        void* p = HostLowHeapAlloc(100 * 1024, &heap);
        REQUIRE(p != nullptr);
        CHECK(HostOwns(p));
        blocks.push_back(p);
    }
    for (void* p : blocks) HeapFree(heap, 0, p);
    const size_t reserved = jet2::arena_reserved();
    for (int i = 0; i < 300; ++i) blocks[i] = HostLowHeapAlloc(100 * 1024, &heap);
    CHECK(jet2::arena_reserved() == reserved);
    MEMORYSTATUS status{};
    GlobalMemoryStatus(&status);
    CHECK(status.dwAvailPhys >= jet2::arena_free_bytes());
    for (void* p : blocks) {
        CHECK(all_zero(p, 100 * 1024));
        HeapFree(heap, 0, p);
    }
}

TEST_CASE("a block taken unset is the heap's like any other, and is not zeroed") {
    void* first = jet2::alloc_unset(4000);
    REQUIRE(first != nullptr);
    CHECK((uintptr_t)first % 16 == 0);
    CHECK(HostOwns(first));
    memset(first, 0x7e, 4000);
    jet2::free_unset(first);
    unsigned char* again = static_cast<unsigned char*>(jet2::alloc_unset(4000));
    CHECK(again == first);   // the room just freed is the first that fits
    CHECK_FALSE(all_zero(again, 4000));
    jet2::free_unset(again);
    void* large = jet2::alloc_unset(2u << 20);
    REQUIRE(large != nullptr);
    CHECK(HostOwns(large));
    jet2::free_unset(large);
    CHECK_FALSE(HostOwns(large));
    jet2::free_unset(nullptr);
}

TEST_CASE("threads that take, own and free blocks at once keep them apart") {
    std::vector<std::thread> threads;
    std::atomic<int> wrong{0};
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([t, &wrong] {
            void* heap = nullptr;
            for (int i = 0; i < 400; ++i) {
                const size_t bytes = 64 + size_t(i * 977 + t * 131) % 200000;
                unsigned char* p = static_cast<unsigned char*>(HostLowHeapAlloc(bytes, &heap));
                if (!p || !all_zero(p, bytes) || !HostOwns(p)) ++wrong;
                memset(p, 0x40 + t, bytes);
                std::this_thread::yield();
                for (size_t at = 0; at < bytes; at += 61)
                    if (p[at] != 0x40 + t) ++wrong;
                HeapFree(heap, 0, p);
            }
        });
    for (std::thread& thread : threads) thread.join();
    CHECK(wrong == 0);
}

TEST_CASE("what the C library gave is not the game heap's") {
    void* c = malloc(64);
    int on_stack = 0;
    void* process = HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, 64);
    CHECK_FALSE(HostOwns(c));
    CHECK_FALSE(HostOwns(&on_stack));
    CHECK_FALSE(HostOwns(process));
    CHECK_FALSE(HostOwns(nullptr));
    free(c);
    HeapFree(GetProcessHeap(), 0, process);
}

TEST_CASE("Jet2's low-memory calls") {
    HostHoldLow();
    LPTHREAD_START_ROUTINE routine = nullptr;
    void* parameter = nullptr;
    HostLowThread(&routine, &parameter);
    CHECK(routine == nullptr);
    (void)g_image;
}
