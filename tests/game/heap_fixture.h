#pragma once
// Guest memory for the heap's tests (spec M11): the XBE's heap defaults (0x0022DFD4-0x0022DFE0), the process-heap
// global (0x0027DCD4) and an empty heap laid out as the process heap is (survey §4.1): the HEAP at kHeap with self-linked
// free lists and virtual-block list, its segment 0 at +0x630 whose blocks start at +0x680, and room up to kLastValid.
// The fake kernel hands out memory from kKernelLow to kKernelHigh. A test writes the blocks it needs and checks the bytes
// the code leaves; create_heap builds a real one in fake-kernel memory.
#include <cstdint>
#include <vector>

#include "guest_memory.h"
#include "kernel_fake.h"
#include "xapi/heap.h"

namespace test_support {

class HeapFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kHeap = 0x00400000;
    static constexpr xmem::GuestAddr kSegment = kHeap + 0x630;
    static constexpr xmem::GuestAddr kFirstBlock = kHeap + 0x680;
    static constexpr xmem::GuestAddr kLastValid = 0x00580000;
    static constexpr xmem::GuestAddr kKernelLow = 0x00600000;
    static constexpr xmem::GuestAddr kKernelHigh = 0x00A00000;

    HeapFixture() : GuestMemory(0x0022D000, kKernelHigh), kernel(*this, kKernelLow, kKernelHigh) {
        // RtlCreateHeap's defaults, as the XBE's data holds them: segment reserve and commit, the decommit thresholds
        // for the free total and for one block (bytes).
        at<uint32_t>(0x0022DFD4) = 0x100000;
        at<uint32_t>(0x0022DFD8) = 0x2000;
        at<uint32_t>(0x0022DFDC) = 0x10000;
        at<uint32_t>(0x0022DFE0) = 0x1000;
        game::xapi::Heap& h = heap();
        for (uint32_t i = 0; i < 128; ++i) {
            const xmem::GuestAddr list = game::xapi::free_list(kHeap, i);
            h.free_lists[i] = {list, list};
        }
        h.virtual_allocd_blocks = {kHeap + 0x58, kHeap + 0x58};
        h.segments[0] = kSegment;
        game::xapi::HeapSegment& s = segment();
        s.heap = kHeap;
        s.base_address = kHeap;
        s.first_entry = kFirstBlock;
        s.last_valid_entry = kLastValid;
        at<uint32_t>(game::xapi::kProcessHeap) = kHeap;
    }

    game::xapi::Heap& heap() { return game::xapi::heap_at(kHeap); }
    game::xapi::HeapSegment& segment() { return game::xapi::segment_at(kSegment); }
    game::xapi::HeapEntry& entry(xmem::GuestAddr address) { return game::xapi::entry_at(address); }
    game::xapi::ListEntry& list(uint32_t index) { return game::xapi::list_at(game::xapi::free_list(kHeap, index)); }

    // The blocks of free list `index`, from head to tail (each block's address, not its links').
    std::vector<xmem::GuestAddr> free_blocks(uint32_t index) {
        std::vector<xmem::GuestAddr> out;
        const xmem::GuestAddr head = game::xapi::free_list(kHeap, index);
        for (xmem::GuestAddr link = list(index).flink; link != head; link = game::xapi::list_at(link).flink)
            out.push_back(link - 8);
        return out;
    }
    // Whether free list `index`'s bitmap bit is set.
    bool in_use_bit(uint32_t index) { return (heap().free_lists_in_use[index / 32] >> (index % 32)) & 1; }

    FakeKernel kernel;
};

}  // namespace test_support
