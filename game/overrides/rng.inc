// The rng area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/rng.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The random number generator (rng.h). The bytes are the originals' own, from the XBE: rng_seed whole, and
// rng_next15 and rng_next_unit up to their masks, where the two (which share the LCG step) first differ.
JSRF_ROW(CDECL, 0x0014C2A0, rng_seed, "8B442404A38CE52200C3", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0014C2B0, rng_next15, "A18CE522006BC05583C07FA38CE5220025FF7F0000C3", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0014C2D0, rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600", nullptr, nullptr)
