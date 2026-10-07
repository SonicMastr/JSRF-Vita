// The random area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/random.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
JSRF_ROW(FASTCALL, 0x00066950, random::next_fraction,
         "518B0169C08D",
         footprints::object_at_ecx<sizeof(random::Generator)>, nullptr)
