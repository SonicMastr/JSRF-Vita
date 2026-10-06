#pragma once
// Guest memory for the data loader's and the zone list's tests (game/src/media/): from 0x001E0000 (the talk table
// 0x001EEB68, the zone list 0x001EFC74, the language 0x001FC724, the heap defaults 0x0022DFD4 and the process-heap
// global 0x0027DCD4) up to the fake kernel's memory, with a process heap made by create_heap at kHeap, so malloc and
// free work as in the game. The loader object, the test's files and records sit between the globals and the heap.
#include <cstdint>
#include <stdexcept>

#include "guest_memory.h"
#include "kernel_fake.h"
#include "media/media.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"

namespace test_support {

class MediaFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kLoader = 0x00300000;   // a Loader (0x1884 bytes)
    static constexpr xmem::GuestAddr kFiles = 0x00310000;    // room for the test's files and records
    static constexpr xmem::GuestAddr kParameters = 0x00230000;
    static constexpr xmem::GuestAddr kHeap = 0x00600000;     // the process heap create_heap makes (the first 64 KB)
    static constexpr xmem::GuestAddr kKernelLow = 0x00600000;
    static constexpr xmem::GuestAddr kKernelHigh = 0x00A00000;

    MediaFixture() : GuestMemory(0x001E0000, kKernelHigh), kernel(*this, kKernelLow, kKernelHigh) {
        // RtlCreateHeap's defaults, as the XBE's data holds them (tests/game/heap_fixture.h).
        at<uint32_t>(0x0022DFD4) = 0x100000;
        at<uint32_t>(0x0022DFD8) = 0x2000;
        at<uint32_t>(0x0022DFDC) = 0x10000;
        at<uint32_t>(0x0022DFE0) = 0x1000;
        at<uint32_t>(kParameters) = 0x30;   // RTL_HEAP_PARAMETERS.Length; the rest stays zero
        const xmem::GuestAddr heap =
            game::xapi::create_heap(game::xapi::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters);
        if (heap != kHeap) throw std::runtime_error("MediaFixture: the process heap is not where the test expects");
        at<uint32_t>(game::xapi::kProcessHeap) = heap;
        kernel.calls.clear();
    }

    game::media::Loader& loader() { return at<game::media::Loader>(kLoader); }
    game::media::ZoneList& zone_list() { return at<game::media::ZoneList>(game::media::kZoneList); }

    // Whether every block the test allocated is free again: the heap's first block is its only one, free and last.
    bool heap_empty() { return game::xapi::entry_at(kHeap + 0x680).flags == game::xapi::kEntryLastEntry; }

    // A committed 4 KB region from XAPI's VirtualAlloc, as the game's loaders get their files.
    xmem::GuestAddr virtual_block() {
        return game::xapi::virtual_alloc(0, 0x1000, game::xapi::kMemReserve | game::xapi::kMemCommit,
                                         game::xapi::kPageReadWrite);
    }

    FakeKernel kernel;
};

}  // namespace test_support
