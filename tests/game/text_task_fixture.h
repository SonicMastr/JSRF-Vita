#pragma once
// Guest memory for the text area's task methods (game/src/text/checkpoints_task.cpp, light_task.cpp): the heap fixture
// (heap_fixture.h, 0x0022D000-0x00A00000) with a process heap made by create_heap on the fake kernel, so the deleting
// destructors' frees and the entries' block frees run for real, and a task manager at kManager laid out as 0x00012210
// leaves one (both run lists empty).
#include <cstdint>

#include "crt/malloc.h"
#include "heap_fixture.h"
#include "task/task.h"
#include "xapi/heap.h"

namespace test_support {

class TextTaskFixture : public HeapFixture {
  public:
    static constexpr xmem::GuestAddr kManager = 0x00280000;
    static constexpr xmem::GuestAddr kProcess = 0x00600000;      // where create_heap puts the process heap
    static constexpr xmem::GuestAddr kParameters = 0x00230000;   // its RTL_HEAP_PARAMETERS

    TextTaskFixture() {
        at<uint32_t>(game::task::kManagerPointer) = kManager;
        for (game::task::RunList& list : manager().run_lists) list.last_link = xmem::guest(&list.first);
        for (uint32_t i = 0; i < 0x30; i += 4) at<uint32_t>(kParameters + i) = 0;
        at<uint32_t>(kParameters) = 0x30;
        const xmem::GuestAddr heap =
            game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters);
        at<uint32_t>(game::xapi::kProcessHeap) = heap;
    }

    game::task::TaskManager& manager() { return at<game::task::TaskManager>(kManager); }

    // A block from the heap, filled with `fill` bytes, as a host pointer.
    template <typename T>
    T* allocate(uint32_t size, uint8_t fill) {
        const xmem::GuestAddr block = game::crt::malloc(size);
        for (uint32_t i = 0; i < size; ++i) at<uint8_t>(block + i) = fill;
        return xmem::host<T>(block);
    }
    // Whether `block` is still allocated: _msize of a freed block is not meaningful, so a test checks instead that
    // the next allocation of the same size gets the block back (a freed block is reused first).
    bool reused_by_next_malloc(xmem::GuestAddr block, uint32_t size) { return game::crt::malloc(size) == block; }
};

}  // namespace test_support
