# Seeded random generators

0x00066950 steps a random generator whose one-dword state the caller keeps (spec M12): the globals 0x00251F28 and 0x00257C80, and the field at +0x78 of another object, across 83 call sites. It is not the global generator of `game/src/rng.cpp` (state 0x0022E58C, spec M7).

| File | Functions |
|---|---|
| `random.h` | `Generator`, the declaration |
| `random.cpp` | `next_fraction` 0x00066950 |

`next_fraction` (thiscall with no stack argument, bound as fastcall of the generator) sets the state to `(state * 0x8D + 0x3CB) & 0x7FFF` and returns it times 2^-15 (the float at 0x001CB0EC) in ST0, unrounded (spec M10-D6). The original's fix-up for a negative FILD (FADD 2^32) never runs, since the value has 15 bits.

The row is in `game/hybrid/src/rows/random.cpp`; the unit tests are `tests/game/test_random_generator.cpp`.
