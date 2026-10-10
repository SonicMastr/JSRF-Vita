// The xapi area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/xapi.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// XAPILIB's heap (game/src/xapi/, spec M11 §4), stdcall like all of its functions. GetProcessHeap's bytes are
// its whole body.
JSRF_ROW(STDCALL, 0x00148E3A, xapi::block_size, "8B4C240C8A41", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x00148991, xapi::extra_stuff, "8B442404F640", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x00148897, xapi::insert_free_block, "558BEC51518B", nullptr, kFreeLists)
// take_uncommitted_range, initialize_heap_segment and grow_block_in_place share their first 6 bytes (a frame of
// 0xC bytes); the 7th tells them apart.
JSRF_ROW(STDCALL, 0x00148261, xapi::take_uncommitted_range, "558BEC83EC0C53", nullptr, kKernelCalls)
// 7 bytes: the game's 0x0006EA40 (rows/media.cpp) starts with the same 6.
JSRF_ROW(STDCALL, 0x00148381, xapi::return_uncommitted_range,
         "8B4C24048B4118",
         footprints::uncommitted_range_returned, nullptr)
JSRF_ROW(STDCALL, 0x001485C0, xapi::destroy_heap_segment, "558BEC518B45", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x0014A838, xapi::process_heap, "A1D4DC2700C3", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x001483A2, xapi::insert_uncommitted_pages, "558BEC53568B", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x001485F2, xapi::coalesce_free_blocks, "558BEC538B5D", nullptr, kFreeLists)
JSRF_ROW(STDCALL, 0x00148435, xapi::find_and_commit_pages, "558BEC515183", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x00148E69, xapi::initialize_heap_segment, "558BEC83EC0C8B45", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0014910E, xapi::decommit_free_block, "558BEC83EC24", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x00148A3C, xapi::grow_block_in_place, "558BEC83EC0C8B55", nullptr, kKernelCalls)
// The entry points. RtlCreateHeap runs once, from XapiInitProcess at the XBE's entry, after the host has patched
// the rows.
JSRF_ROW(STDCALL, 0x00148F87, xapi::extend_heap, "558BEC83EC10", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x001493B8, xapi::create_heap, "6A6868D80B1E", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x001489AD, xapi::destroy_heap, "558BEC51578B", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x001497DC, xapi::allocate, "687801000068", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x00149F5E, xapi::free_block, "6A5068F80B1E", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0014A12E, xapi::reallocate, "682001000068", nullptr, kKernelCalls)
// XAPI's wrappers over the heap.
JSRF_ROW(STDCALL, 0x0014A821, xapi::heap_free, "FF74240CFF74", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0014A83E, xapi::local_alloc, "8B442404FF74", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0014A85B, xapi::local_free, "FF7424046A00", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0014A805, xapi::heap_destroy, "FF742404E89F", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x00145A2F, xapi::virtual_alloc, "558BECFF7514", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x00145A5D, xapi::virtual_free, "558BECF64511", nullptr, kKernelCalls)
