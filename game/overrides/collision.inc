// The collision area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/collision.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// add_entry's two siblings (0x000162E0, 0x00016320) differ from it only in the last link's offset, at its
// third byte (MOV EDX,[ECX+0x20]).
JSRF_ROW(THISCALL, 0x000162A0, collision::add_entry, "8B51208B4424", footprints::collision_entry_added, nullptr)
// It frees, through the CRT's heap (spec M11-D3).
JSRF_ROW(STDCALL, 0x00019760, collision::free_block, "8B44240450E8", nullptr, kKernelCalls)
