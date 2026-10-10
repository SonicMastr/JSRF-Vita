# M10: The math library — Design

- **Date:** 2026-10-06
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work runs inline (AGENTS "How work is organised").
- **Parent specs:**
  - the umbrella, `2026-10-01-jsrf-decomp-architecture-design.md` §11 ("Ongoing: game decomp");
  - M9, `2026-10-06-m9-portable-game-code-design.md`, whose rules (portable core, `Float4`, the floating-point rules, footprints, the portable check) this milestone follows unchanged.
- **Starting point:** M9 is merged (PR #12).
  - 39 of the game's 4,795 functions are replaced: the RNG and 36 of MMATRIX's 41.
  - M9 deferred MMATRIX's 0x001BAF70, 0x001BB460 and 0x001BB9C0, because they need an approximate reciprocal, `fpatan` helpers or both (M9-D6 f).

## 1. Goal and exit criteria

**Goal.** Decompile the game's math library, the 63 functions at 0x0014B7A0–0x0014CDB0 around the RNG. They cover:
- vector arithmetic and lengths;
- normalize;
- planes, triangles and point-in-triangle tests;
- angles from `atan2` and `asin`;
- conversions to integers;
- clamps.

To do that, give the portable core the three seams M9-D6 f left open:
- approximate reciprocals;
- x87 transcendentals;
- conversions to integers.

With them, finish MMATRIX's three remaining arithmetic functions.

**Exit criteria.**
1. **Estimates (M10-D1).**
   - `Float4::reciprocal_estimate()` and `Float4::rsqrt_estimate()`, plus scalar `game::reciprocal_estimate(float)` and `game::rsqrt_estimate(float)`, in `float4.h`.
   - SSE runs `rcpss`/`rsqrtss`; NEON runs FRECPE/FRSQRTE and one Newton step; scalar runs the exact division.
   - Unit tests check every backend against the error bound and the special values. On x86 they also check the hardware result bit for bit.
2. **x87 transcendentals (M10-D2).**
   - `game::x87::atan2_to_angle(double y, double x, float scale)` has a portable implementation, and an exact one that `game_hybrid` installs at boot.
   - Unit tests compare the two.
3. **Conversions to integers (M10-D3).**
   - `game::round_to_int32` and `game::truncate_to_int32` give x86's results for ties, NaN, infinities and out-of-range values on every target.
   - Unit tests cover all of those.
4. **`Float4` shuffles (M10-D5).** `shuffle<i0, i1, i2, i3>()` and `with_lane0(float)`, bit-identical across backends, are added to the M9 test.
5. **The math library and MMATRIX.**
   - Every function §4 lists as in scope has:
     - portable code in `game/src/math/` (MMATRIX's in `game/src/matrix/`);
     - a row, with a footprint where it writes outside the globals;
     - unit tests.
   - Every-call A/B over 60 virtual seconds of `new_game.txt` shows no difference.
   - `integration_diff` covers the new rows: sampled A/B, hash-compared with the pristine run, and the not-reached list updated.
6. **Builds and docs.**
   - Both Windows presets and x64 build warning-free, and all their tests pass.
   - `scripts/portable_check.sh` passes.
   - AGENTS lists the new seams and the comparison rules.
   - README and the umbrella give the milestone's status.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M10-D1 | **Estimates are the target's fastest instruction, with x86's accuracy as the contract.** The contract is a relative error of at most 1.5·2⁻¹². Special values follow x86: rcp(±0) = ±∞, rcp(±∞) = ±0, rsqrt(+0) = +∞, rsqrt(−0) = −∞, rsqrt(x<0) = NaN, rsqrt(+∞) = +0. Outside the contract: denormal inputs, and finite inputs above 2¹²⁶ in magnitude, whose reciprocal (and, for the rsqrt, NEON's Newton term y·y) is denormal. RCPSS flushes it to zero, the scalar backend keeps it, AArch64's FRECPE returns a denormal estimate, and ARMv7 NEON flushes y·y, which leaves its rsqrt 1.5 times too large. The game's values stay far below.<br><br>SSE (x86, x86-64) runs `rcpss`/`rsqrtss`, so the hybrid host and a native x86 build give the original's exact bits on the same CPU (the tables differ between Intel and AMD).<br><br>NEON (AArch64, and ARMv7 when enabled) runs FRECPE or FRSQRTE, about 8 bits, then one Newton step for about 16 bits. The steps are written as FRECPS(x, y) and FRSQRTS(x, y·y), whose 0·∞ case returns 2 and 1.5, so the special values survive.<br><br>The scalar backend computes 1/x and 1/√x exactly. | Estimate bits differ among x86 CPUs, so one universal CPU-independent approximation cannot match every reference. A captured profile can reproduce a chosen reference. Amended by M15-D12: a build with a verified reference-CPU profile reproduces that CPU's SSE estimate bits on non-SSE targets for cross-host hashing. The original accuracy-only rule applies without a profile. What can be kept without a profile is exactness where A/B runs (the hybrid host) and the accuracy the game was written for everywhere else. NEON's raw estimate alone is less accurate than x86's. |
| M10-D2 | **x87 transcendentals go through `game::x87`.** The core declares each x87 sequence the game uses as one function with a portable body. `game_hybrid` installs exact versions at boot (`install_exact_x87()`) through a table of function pointers; a null entry means portable. The exact versions run the original's instructions (MSVC x86 inline assembly, allowed in the hybrid layer only).<br><br>M10 needs one: `atan2_to_angle(y, x, scale)`, which is FPATAN, FMUL dword, then FISTP (0x0014C7D0, and 0x0014C770 and 0x0014C7A0 after an exact square root). Its portable body is `round_to_int32(std::atan2(y, x) * scale)` in double. It differs from the x87 only when the scaled angle lies within about 10⁻¹¹ of a half-integer.<br><br>Arguments are doubles: the original computes them at 53-bit precision (the control word, M9-D6 c), so a double holds them exactly. | The core stays ISA-agnostic; the hybrid host keeps A/B exact; a native build runs the platform's `atan2`. The seam sits at the granularity of the whole instruction sequence, because rounding FPATAN's extended result to double before the multiply would round twice. |
| M10-D3 | **Conversions to integers have named helpers with x86's results.** `round_to_int32(double)` reproduces FISTP and CVTSS2SI under round-to-nearest-even: ties go to even. `truncate_to_int32(double)` reproduces CVTTSS2SI: toward zero. Both return 0x80000000 for NaN, ±∞ and values outside the int32 range, where C++ conversion is undefined and ARM would saturate. The bodies use explicit range checks and `std::nearbyint` (with the rounding mode at its default), or a cast after the check. The game never changes either rounding mode: a census of the XBE found no `fldcw` in game code and no `ldmxcsr` anywhere. | One rule, tested at its edges, instead of 4 ad-hoc casts. |
| M10-D4 | **Comparisons keep the original's unordered outcome.** After COMISS or UCOMISS a, b:<br>- `ja`/`cmova` → `a > b`;<br>- `jae` → `a >= b`;<br>- `jb` → `!(a >= b)`;<br>- `jbe` → `!(a > b)`;<br>- `je` → `!(a < b \|\| a > b)`;<br>- `jne` → `a < b \|\| a > b`.<br>An x87 FCOM followed by FNSTSW and a TEST of AH is mapped by its condition bits (C0, C2, C3), and the source comment cites the pattern. A NaN operand then takes the same branch in C++ as in the original. | `jb` and `je` are taken when the operands are unordered, and a plain `a < b` or `a == b` would not be. Control flow on NaN is part of the behaviour (M9-D6 g excludes only NaN payloads). |
| M10-D5 | **`Float4` gains `shuffle<i0, i1, i2, i3>()`** (SHUFPS of one register with itself) **and `with_lane0(float)`** (MOVSS register to register: lane 0 replaced, lanes 1-3 kept), on every backend. | 0x001BB460 (the matrix inverse) swaps lanes and merges lane 0. Both are moves, so they are exact everywhere. |
| M10-D6 | **x87 results are returned as what the original leaves in ST0.** A function that ends with FLD of a stored float returns `float`; one that returns an unrounded x87 result returns `double`. Both bind with ST0 returns (M7-D3), and A/B compares them as the declared type. A result the original also stores in a global (the scratch dwords 0x00264B80 and 0x00264BB4) is stored there too. | The caller may use an unrounded ST0 at full precision. The scratch stores are writes to the game globals, which A/B compares. |
| M10-D7 | **Scope, bottom-up (M9-D4).** In scope:<br>- the math library less the RNG (already replaced);<br>- MMATRIX's 0x001BAF70, 0x001BB460 and 0x001BB9C0.<br>Deferred:<br>- 0x0014C910 builds the angle table with FSINCOS and calls XAPI's `VirtualAlloc` (0x00145A2F);<br>- 0x0014CAA0 and 0x0014CAD0 call 0x0014C910 and XAPI's `VirtualFree` (0x00145A5D).<br>Those wait with MMATRIX's 0x001BB690 and 0x001BB720 for a milestone that gives XAPI's memory functions portable replacements. | The allocator is XAPI code that runs natively in the XBE, and a portable caller needs a portable callee. |

## 3. Layout

```
game/include/game/float4.h        + estimates (Float4 and scalar), shuffle, with_lane0
game/include/game/convert.h       round_to_int32, truncate_to_int32
game/include/game/x87.h           the x87 sequences: declarations and the exact-hook table
game/src/x87.cpp                  portable bodies and the hook dispatch
game/src/math/*.{h,cpp}           the math library (vectors, geometry, angles, conversions)
game/src/matrix/                  + look_at (0x001BAF70), invert (0x001BB460), 0x001BB9C0
game/hybrid/src/x87_exact.cpp     MSVC x86 inline-assembly bodies; install_exact_x87()
game/hybrid/src/footprints.*      every row's footprint (MMATRIX's, renamed from matrix_footprints.*, and the math rows')
tests/game/test_float4.cpp        + the estimates, shuffle and with_lane0 on every backend
tests/game/math_fixture.h         guest memory for the math tests
tests/game/test_convert.cpp, test_x87.cpp, test_math_*.cpp, test_matrix_derived.cpp
tests/game_hybrid/test_x87_exact.cpp, test_footprints.cpp (renamed from test_matrix_footprints.cpp)
```

## 4. Inventory

The library's 63 functions:
- **In scope** (57 of them; 60 with MMATRIX's three). Each one's behaviour, convention and ordering is recorded in its source comment from the disassembly.
  - **Vectors (fastcall unless noted):**
    - add: 0x0014C300, 0x0014C340;
    - scale: 0x0014C370;
    - cross product: 0x0014C3B0;
    - dot products, lengths and distances: 0x0014C4C0, 0x0014C500, 0x0014C530, 0x0014C580, 0x0014C6B0, 0x0014C820, 0x0014CB60, 0x0014CBA0, 0x0014CD80;
    - normalize (`rsqrtss`): 0x0014C410, 0x0014C460, 0x0014C5C0;
    - the rest: 0x0014C620, 0x0014C640, 0x0014C660 (`rcpss`), 0x0014C6F0, 0x0014C730, 0x0014C800, 0x0014C890, 0x0014C8B0, 0x0014CCF0, 0x0014CD50.
  - **Planes, triangles and points:**
    - 0x0014B7A0, 0x0014B800, 0x0014B860;
    - 0x0014B910 and 0x0014C1C0 (`rsqrtss`);
    - the point-in-triangle tests 0x0014B9B0, 0x0014BAB0 and 0x0014BBB0, and 0x0014BCB0, which picks one by the normal's largest component and jumps to it;
    - 0x0014BD00;
    - 0x0014BD80 (`rsqrtss`) and 0x0014BE70, which stores two values and jumps to 0x0014BD80;
    - 0x0014BE90;
    - 0x0014C100 (`rcpss`);
    - 0x0014C250.
  - **Angles:** 0x0014C770 (asin), 0x0014C7A0 and 0x0014C7D0 (atan2), all through `x87::atan2_to_angle`.
  - **Scalars and conversions:**
    - 0x0014C690 (CVTSS2SI) and 0x0014C6A0 (CVTTSS2SI);
    - 0x0014C7F0 (fabs);
    - 0x0014C840, 0x0014CC60 and 0x0014CC80 (integer min and max);
    - 0x0014C850 and 0x0014C870 (x87 compares);
    - 0x0014CBD0 and 0x0014CCD0 (conversions);
    - 0x0014CCA0 (clamp, `maxss`/`minss`);
    - 0x0014CAF0 and 0x0014CB20 (the angle table's globals).
  - **MMATRIX:**
    - 0x001BAF70, look-at (`rsqrtss`, `rcpss`);
    - 0x001BB460, the inverse by Gauss-Jordan elimination (`rcpss`, lane shuffles);
    - 0x001BB9C0, which calls 0x0014C7F0, 0x0014C7D0, 0x0014CCA0 and 0x0014C770.
- **Already replaced:** the RNG, 0x0014C2A0, 0x0014C2B0 and 0x0014C2D0.
- **Deferred:** 0x0014C910, 0x0014CAA0 and 0x0014CAD0 (M10-D7).

Execution may move a function to the deferred list when its disassembly shows something this survey missed: a register input, or a callee that is not portable. The plan's ledger records each one.

## 5. Execution order

1. Seams: `convert.h`, the estimates and shuffles in `float4.h`, `x87.h` with the hybrid's exact versions and `install_exact_x87()` at boot.
2. The math library, in groups: vectors, then scalars and conversions, then angles, then planes and triangles. Each group has unit tests, rows with footprints, and an A/B run.
3. MMATRIX's remaining three.
4. `integration_diff`, `decomp_progress`, docs; the full suite on both presets and the portable check; the final review; the PR.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | A comparison mapped without its unordered case changes control flow on a NaN. | M10-D4's table, cited in each source comment; unit tests feed NaN to every branching function. |
| R2 | The portable `atan2_to_angle` differs from the x87 in an angle the game relies on. | Only near half-integer products, about once in 10¹² per call. The hybrid host is exact, and native builds accept it, as for the estimates (M10-D1). |
| R3 | A geometry structure's layout (plane, triangle) is guessed wrong. | `static_assert` on every offset the code uses, cited from the disassembly; A/B compares the results. |
