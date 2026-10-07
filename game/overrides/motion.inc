// The motion area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/motion.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// It writes only the frame, its second stack argument.
JSRF_ROW(CDECL, 0x0005E030, motion::advance_frame, "D944240C8B4C", (footprints::object_at_argument<1, 4>), nullptr)
