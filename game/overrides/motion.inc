// The motion area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/motion.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// It writes only the frame, its second stack argument.
JSRF_ROW(CDECL, 0x0005E030, motion::advance_frame, "D944240C8B4C2408D8018B542404D95C240C8B44240C89018B", (footprints::object_at_argument<1, 4>), nullptr)
// Read-only interval lookup used by the interpolation caller at 0x000B45F5.
// ECX is only forwarded to recursion; four stack arguments and RET 16 match
// STDCALL without an object argument (0x000B3E10..0x000B3F3A, M16-D5).
JSRF_ROW(STDCALL, 0x000B3E10, find_key_interval, "538B5C240855", footprints::nothing, nullptr)
