# The math library

The game's math library, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m10-math-library-design.md`): the 63 functions at 0x0014B7A0-0x0014CDB0, around the RNG.

| File | Functions |
|---|---|
| `math.h` | The structures (spheres, segments, triangles, the angle table's saved state) and every declaration with its address and convention |
| `vector.cpp` | Vector arithmetic, lengths and distances, normalize (rsqrt estimate), the x87 dot product, rotation about Y, negation |
| `scalar.cpp` | Conversions to integers, absolute value, square root, min and max (with the x87's NaN outcome), clamps, interpolation of scalars and colours |
| `angle.cpp` | Sine, cosine and tangent from the angle table; asin, acos and atan2 angles through the x87 seam; saving and restoring the table |
| `geometry.cpp` | Spheres, segments, lines, planes and triangles: closest points, distances, point-in-triangle, intersection |

They use the three seams of spec M10:
- the estimates in `game/float4.h`;
- the conversions in `game/convert.h`;
- the x87 sequences in `game/x87.h`, which the hybrid host makes exact.

Comparisons keep the original's outcome for NaN (M10-D4). The hybrid layer's rows and footprints are in `game/hybrid/src/replacements.cpp` and `footprints.cpp`. The unit tests are `tests/game/test_math_*.cpp`.

## Not decompiled yet

| Address | Function | Why |
|---|---|---|
| 0x0014C910 | build the angle table | FSINCOS, and XAPI's `VirtualAlloc` (spec M10-D7) |
| 0x0014CAA0 | create the table | calls 0x0014C910 |
| 0x0014CAD0 | free the table | XAPI's `VirtualFree` |

The RNG (0x0014C2A0, 0x0014C2B0, 0x0014C2D0) is in `game/src/rng.cpp` (spec M7).

## Checked in the game

Every-call A/B over 60 virtual seconds of `tests/integration/inputs/new_game.txt` (2026-10-06) made 15,449,520 comparisons with no difference:
- 2,971,066 for the vectors, from 6 calls of `math::distance_squared` to 982,222 of `math::subtract`;
- 12,478,454 for the scalars, angles and geometry, including 143,265 `math::atan2_angle` through the exact x87 hooks.

`integration_diff` then samples every 64th call. These are never called in that run (`kNotReached` in `tests/integration/test_diff.cpp`), so they rely on their unit tests and on the lockstep comparison:
- `math::subtract_in_place`, `math::horizontal_distance_squared`, `math::rotate_y`, `math::negate`;
- `math::lerp_scalar`, `math::lerp_color`, `math::clamp_int`, `math::clamp_uint`, `math::scale_to_int`, `math::hypotenuse`;
- `math::make_ray`, `math::planes_facing`;
- `math::inside_yz`, `math::inside_zx`, `math::inside_xy`, which the original reaches only by the tail jump in 0x0014BCB0. A/B of `math::point_in_triangle` does not compare them: when it runs the original 0x0014BCB0, its tail jump lands on the replaced C++, so both sides run the same `inside_*`.
