# M10 Math Library Implementation Plan

> **For agentic workers:** executed inline by the main session (AGENTS "How work is organised"). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Decompile the game's math library (0x0014B7A0–0x0014CDB0) and MMATRIX's last three arithmetic functions into portable C++, with three new seams: estimates, x87 transcendentals and conversions to integers.

**Architecture:** M9's design, unchanged (portable core, `game_hybrid` bindings and footprints, `Float4`). The seams are:
- estimates: `Float4` and scalar, with SSE, NEON and scalar backends;
- conversions: plain C++ with explicit range checks;
- x87 sequences: a portable body, plus exact x87 bodies that the hybrid host installs at boot.

**Spec:** `docs/superpowers/specs/2026-10-06-m10-math-library-design.md`

## Global constraints

- M9's global constraints all hold. The core has no conventions, no asm, no `<windows.h>`, and intrinsics only in `float4.h`. The floating-point options come from `JSRF_GAME_FP_OPTIONS`.
- The comparison mapping is M10-D4's, cited in each function's comment. A NaN goes the original's way.
- Results the original also stores in 0x00264B80 or 0x00264BB4 are stored there too (M10-D6).
- Every row has the original's own bytes, up to the first byte no other row starts with (`prefixes.py` in the scratchpad).
- Every task ends with the portable check (WSL) before its commit.

---

### Task 1: Conversions (`convert.h`)

- [ ] Write `tests/game/test_convert.cpp`. It covers ties (0.5→0, 1.5→2, 2.5→2, −0.5→−0, −1.5→−2), ±2³¹ and their neighbours, NaN, ±∞ (0x80000000), and truncation toward zero (−1.7→−1).
- [ ] Implement `game/include/game/convert.h` (header-only):
  - `round_to_int32(double)`: `std::nearbyint`, then the range check on the rounded value (so 2147483647.5, which rounds to 2³¹, gives INT32_MIN);
  - `truncate_to_int32(double)`: `std::trunc`, then the same range check;
  - the range check is `-2147483648.0 <= r && r <= 2147483647.0`, false for NaN; outside it the result is INT32_MIN (0x80000000).
- [ ] Commit.

### Task 2: Estimates and shuffles in `Float4`

- [ ] Extend `tests/game/test_float4.cpp`:
  - check every backend's estimate against the exact value within 1.5·2⁻¹², and the special values;
  - on SSE, `reciprocal_estimate(x) == _mm_rcp_ss` is checked through the scalar API on x86 builds only (`#if JSRF_FLOAT4_SSE`);
  - check that shuffles and `with_lane0` give the scalar reference's result bit for bit.
- [ ] Implement them in `float4.h`:
  - `Float4Scalar`: exact;
  - SSE: `_mm_rcp_ps`, `_mm_rsqrt_ps`, `_mm_shuffle_ps`, `_mm_move_ss`;
  - NEON: `vrecpeq_f32` with `vrecpsq_f32(x, y)`, `vrsqrteq_f32` with `vrsqrtsq_f32(x, y*y)`, and lane get/set for shuffles;
  - the scalar `game::reciprocal_estimate(float)` and `game::rsqrt_estimate(float)` use lane 0.
- [ ] Commit.

### Task 3: The x87 seam

- [ ] Write `tests/game/test_x87.cpp`, which checks the portable body against hand-worked angles that are not at a tie, and `tests/game_hybrid/test_x87_exact.cpp`, which checks that the exact version gives what the x87 gives through the same inline assembly that the original's helper 0x0014C7D0 uses.
- [ ] Implement `game/include/game/x87.h` and `game/src/x87.cpp` (the hook table and `set_exact_hooks()`), `game/hybrid/src/x87_exact.cpp` (`__asm` FLD/FLD/FPATAN/FMUL/FISTP and `install_exact_x87()`), and the call in `host/boot.cpp` before the replacements are patched.
- [ ] Commit.

### Tasks 4-7: the library, in groups

Each group follows the same shape as M9 Tasks 7-10:
- read the disassembly;
- write unit tests on `GuestMemory`, with values that make grouping, ties and NaN branches matter;
- write the code in `game/src/math/`;
- add rows and footprints;
- run A/B with `--ab-every 1` on release and record the counts;
- run the portable check;
- commit.

The groups:
- Task 4, vectors;
- Task 5, scalars and conversions;
- Task 6, angles;
- Task 7, planes and triangles.

### Task 8: MMATRIX's last three

0x001BAF70 (look-at), 0x001BB460 (inverse) and 0x001BB9C0, each with the same steps.

### Task 9: `integration_diff`, progress, docs, review, PR

- [ ] Add the newly unreached functions to `kNotReached`, run `integration_diff`, and update `decomp_progress`'s documented numbers.
- [ ] Update AGENTS (seams, comparisons), README (status) and the umbrella's M10 row.
- [ ] Run the full suite on debug and release, x64, and the portable check.
- [ ] Final review by `sdd-reviewer` (opus), one fix round, then the PR and the merge.
