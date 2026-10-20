# The math library

The game's math library, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m10-math-library-design.md`): the 63 functions at 0x0014B7A0-0x0014CDB0, around the RNG.

| File | Functions |
|---|---|
| `math.h` | The structures (spheres, segments, triangles, the angle table's saved state) and every declaration with its address and convention |
| `vector.cpp` | Vector arithmetic, lengths and distances, normalize (rsqrt estimate), the x87 dot product, rotation about Y, negation |
| `scalar.cpp` | Conversions to integers, absolute value, square root, min and max (with the x87's NaN outcome), clamps, interpolation of scalars and colours |
| `angle.cpp` | Sine, cosine and tangent from the angle table; asin, acos and atan2 angles through the x87 seam; saving and restoring the table |
| `angle_table.cpp` | Building, creating and freeing the angle table: FSINCOS through the x87 seam, in memory from XAPI's `VirtualAlloc` (spec M11) |
| `geometry.cpp` | Spheres, segments, lines, planes and triangles: closest points, distances, point-in-triangle, intersection |

They use the three seams of spec M10:
- the estimates in `game/float4.h`;
- the conversions in `game/convert.h`;
- the x87 sequences in `game/x87.h`, which the hybrid host makes exact.

Comparisons keep the original's outcome for NaN (M10-D4). `max_float` and `min_float` also keep the original's operand on a tie of +0 and -0 (its FCMOV picks on the flags) and return a selected signalling NaN quieted, as the original's FLD loads it; they choose through the bits, since MSVC x86 folds the plain ternaries into MAXSS and MINSS with their operands reordered. The sum of squares behind the lengths, distances and normalizations, and the normalizations' products, take the matrix library's fast path (spec M18-D8, `game/src/matrix/README.md`): plain float arithmetic tested for NaN once, and SSE's NaN rule after each operation (M15-D13) only when a result is NaN. The two helpers live in `vector_fast_path.h`, templates on the arithmetic type, so that `tests/game/test_math_vector.cpp` also runs them with a float whose NaN results are deliberately wrong: a missing recomputation fails there on every target. The hybrid layer's rows and footprints are in `game/hybrid/src/replacements.cpp` and `footprints.cpp`. The unit tests are `tests/game/test_math_*.cpp`.

M11 decompiled the three functions M10 deferred (spec M10-D7): `math::build_angle_table` (0x0014C910), `math::create_angle_table` (0x0014CAA0) and `math::free_angle_table` (0x0014CAD0). Their FSINCOS is the x87 seam's `sin_cos` (spec M11-D7); its exact and portable bodies agree at all 4,096 angles of the table (`tests/game_hybrid/test_x87_exact.cpp`). They allocate, so they are lockstep-only rows (spec M11-D3), checked by the hash comparison.

The RNG (0x0014C2A0, 0x0014C2B0, 0x0014C2D0) is in `game/src/rng.cpp` (spec M7).

## Checked in the game

Every-call A/B over 60 virtual seconds of `tests/integration/inputs/new_game.txt` (2026-10-06) made 15,449,520 comparisons with no difference:
- 2,971,066 for the vectors, from 6 calls of `math::distance_squared` to 982,222 of `math::subtract`;
- 12,478,454 for the scalars, angles and geometry, including 143,265 `math::atan2_angle` through the exact x87 hooks.

`integration_diff` then samples every 64th call. These are never called in that run (`kNotReached` in `tests/integration/test_diff.cpp`), so they rely on their unit tests and on the lockstep comparison:
- `math::subtract_in_place`, `math::horizontal_distance_squared`, `math::rotate_y`, `math::negate`;
- `math::lerp_scalar`, `math::lerp_color`, `math::clamp_int`, `math::clamp_uint`, `math::scale_to_int`, `math::hypotenuse`;
- `math::make_ray`, `math::planes_facing`;
- `math::clamp_float` since plan M18 T6.4: in the garage only the gamma ramp (0x00151DD0) calls it, and its C++ calls it directly;
- `math::reciprocal` (0x00186A90, spec M19-D4): the render library's 0x00152E90, 0x001533D0 and 0x00153520 call it; every-call A/B over new_game.txt, fast_route213.txt and garage_free_roam.txt (2026-10-20) made 0 comparisons;
- `math::inside_yz`, `math::inside_zx`, `math::inside_xy`, which the original reaches only by the tail jump in 0x0014BCB0. A/B of `math::point_in_triangle` does not compare them: when it runs the original 0x0014BCB0, its tail jump lands on the replaced C++, so both sides run the same `inside_*`.
