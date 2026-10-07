// The digits area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/digits.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
JSRF_ROW(CDECL, 0x001087D0, digits::write_digits, "8B542404538B", footprints::digits_written, nullptr)
