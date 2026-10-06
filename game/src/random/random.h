#pragma once
// The game's seeded random generators: a one-dword state that a caller keeps (the globals 0x00251F28 and 0x00257C80,
// and a field at +0x78 of another object), stepped by 0x00066950. They are distinct from the global generator at
// 0x0022E58C (game/src/rng.cpp), whose step is state * 0x55 + 0x7F.
#include <cstdint>

namespace game::random {

constexpr uint32_t kScale = 0x001CB0EC;   // the float 2^-15 (0x38000000) the value is multiplied by

struct Generator {
    uint32_t state;
};
static_assert(sizeof(Generator) == 4, "one dword");

// 0x00066950, thiscall with no stack arguments (fastcall of the generator): state = (state * 0x8D + 0x3CB) & 0x7FFF,
// with the multiply wrapping in 32 bits; returns state * 2^-15 in ST0, a fraction in [0, 1).
double next_fraction(Generator* self);

}  // namespace game::random
