#pragma once
// The game's random number generator (spec M7 §1 criterion 2): a linear congruential generator whose state is the
// dword at 0x0022E58C (RNG1 of the M4b survey §4.1). Three functions use it, each a cdecl leaf; cdecl is MSVC x86's
// default, so the hybrid layer binds these directly (spec M9-D3).
#include <cstdint>

namespace game {

// 0x0014C2A0: stores the seed (MOV EAX,[ESP+4]; MOV [0x0022E58C],EAX; RET).
void rng_seed(uint32_t seed);
// 0x0014C2B0: state = state * 0x55 + 0x7F; returns state & 0x7FFF.
uint32_t rng_next15();
// 0x0014C2D0: steps the state the same way, keeps its low 16 bits in the dword at 0x00264BB4, and returns them as a
// float times the float at 0x001E0E9C (0x37800080, about 2^-16), in ST0.
float rng_next_unit();

// The planted bad replacement of spec M7 §1 criterion 5: rng_next_unit with the multiplier 0x56. Never enabled by
// default; integration_diff enables it to prove that A/B and the bisection find it. rng_next_unit is the generator
// the game exercises (over 100,000 calls in the first 120 s of the New Game run; rng_next15 is not called there).
float planted_rng_next_unit();

}  // namespace game
