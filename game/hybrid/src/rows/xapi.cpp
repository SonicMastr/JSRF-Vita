// game::replacements()'s rows for one area (spec M12-D9):
// XAPILIB's heap and XAPI's virtual memory (game/src/xapi/, spec M11 §4).
#include "rows/rows.h"

#include "footprints.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"

namespace game::rows {

std::vector<Replacement> xapi() {
    return {
        // XAPILIB's heap (game/src/xapi/, spec M11 §4), stdcall like all of its functions. GetProcessHeap's bytes are
        // its whole body.
        JSRF_REPLACE_STDCALL(0x00148E3A, xapi::block_size, "8B4C240C8A41"),
        JSRF_REPLACE_STDCALL(0x00148991, xapi::extra_stuff, "8B442404F640"),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148897, xapi::insert_free_block, "558BEC51518B"), kFreeLists),
        // take_uncommitted_range, initialize_heap_segment and grow_block_in_place share their first 6 bytes (a frame of
        // 0xC bytes); the 7th tells them apart.
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148261, xapi::take_uncommitted_range, "558BEC83EC0C53"), kKernelCalls),
        // 7 bytes: the game's 0x0006EA40 (rows/media.cpp) starts with the same 6.
        with_footprint(JSRF_REPLACE_STDCALL(0x00148381, xapi::return_uncommitted_range, "8B4C24048B4118"),
                       footprints::uncommitted_range_returned),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001485C0, xapi::destroy_heap_segment, "558BEC518B45"), kKernelCalls),
        JSRF_REPLACE(0x0014A838, xapi::process_heap, "A1D4DC2700C3"),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001483A2, xapi::insert_uncommitted_pages, "558BEC53568B"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001485F2, xapi::coalesce_free_blocks, "558BEC538B5D"), kFreeLists),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148435, xapi::find_and_commit_pages, "558BEC515183"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148E69, xapi::initialize_heap_segment, "558BEC83EC0C8B45"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014910E, xapi::decommit_free_block, "558BEC83EC24"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148A3C, xapi::grow_block_in_place, "558BEC83EC0C8B55"), kKernelCalls),
        // The entry points. RtlCreateHeap runs once, from XapiInitProcess at the XBE's entry, after the host has patched
        // the rows.
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148F87, xapi::extend_heap, "558BEC83EC10"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001493B8, xapi::create_heap, "6A6868D80B1E"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001489AD, xapi::destroy_heap, "558BEC51578B"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001497DC, xapi::allocate, "687801000068"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00149F5E, xapi::free_block, "6A5068F80B1E"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A12E, xapi::reallocate, "682001000068"), kKernelCalls),
        // XAPI's wrappers over the heap.
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A821, xapi::heap_free, "FF74240CFF74"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A83E, xapi::local_alloc, "8B442404FF74"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A85B, xapi::local_free, "FF7424046A00"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A805, xapi::heap_destroy, "FF742404E89F"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00145A2F, xapi::virtual_alloc, "558BECFF7514"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00145A5D, xapi::virtual_free, "558BECF64511"), kKernelCalls),
    };
}

}  // namespace game::rows
