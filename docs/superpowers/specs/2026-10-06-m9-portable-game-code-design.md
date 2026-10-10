# M9: Portable game code — Design

- **Date:** 2026-10-06
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work runs inline (AGENTS "How work is organised").
- **Parent spec:** the umbrella `2026-10-01-jsrf-decomp-architecture-design.md`.
  - §11 "Ongoing: game decomp". All original game code is replaced, which unlocks x64 and the GLES2 and GXM backends.
  - §10: the verification layers (A/B, lockstep).
  - D3: differential testing in place of byte matching.
- **Starting point:** M8 is merged.
  - `game/` holds three decompiled functions, the RNG.
  - They are behind byte-checked JMPs (M7-D2), with A/B mode (M7-D4, D5) and the bisection tool (M7-D7).
  - That library builds for x86 only. Its conventions are MSVC x86 keywords in the function types.
- **The user's direction (2026-10-06):** the decompiled code must be fully ISA-agnostic C/C++.
  - It must end up as optimised native code for x86-64 or ARM, before any VitaSDK work, for performance, NEON use, and the best balance of GPU and CPU.
  - There is no static recompilation, and no translation layer from x86 to ARM.

## 1. Goal and exit criteria

**Goal.** Decompiled game functions are portable C++17. On the hybrid host each one runs in place of the original, and is checked against it. The same source builds natively for x86-64 and ARM. The first whole subsystem is decompiled that way, with packed-float code that maps onto SSE and NEON: MMATRIX, the game's hand-written SSE matrix stack.

**Exit criteria.**

1. **A portable core and a hybrid layer.**
   - The core (`game/`, target `game`):
     - holds the decompiled functions;
     - builds in every configuration (§3, criterion 5);
     - contains no inline assembly and no calling-convention keyword;
     - contains no x86 or ARM intrinsics outside `game/include/game/float4.h` (M9-D5);
     - contains nothing MSVC-only;
     - is warning-free under MSVC `/W4`, GCC and Clang `-Wall -Wextra`.
   - The hybrid layer (`game/hybrid/`, target `game_hybrid`) is x86 Windows only. It holds what the hybrid host needs and nothing else:
     - the replacement table;
     - the convention bindings (M9-D3);
     - the A/B entries;
     - `game::orig`;
     - the A/B footprints (M9-D7).
2. **Guest memory (`libs/xmem`).** A dependency-free C++17 library with:
   - guest addresses (`xmem::GuestAddr`, 32 bits);
   - their translation to and from host pointers through one base;
   - `xmem::GuestPtr<T>`, a 4-byte pointer for fields of Xbox-layout structures (M9-D2).

   The hybrid host's base is 0, which is the identity mapping. The unit tests run the game code on a test buffer at a non-zero base, so a pointer used without translation reads the wrong memory and fails its test. On x64 a host pointer also cannot round-trip through 32 bits.
3. **`Float4`.** It provides four floats with:
   - unaligned load and store;
   - splat;
   - add, subtract and multiply;
   - lane access.

   It has an SSE backend (x86, x86-64), a NEON backend (AArch64, and ARMv7 when asked for: M9-D5) and a scalar backend. The scalar backend is the reference and always built. A unit test checks each operation of the native backend bit for bit against the scalar one, over finite values, zeros, infinities and denormals.
4. **MMATRIX, decompiled.**
   - Every function of the `MMATRIX` section that §4 lists as in scope is decompiled into `game/src/matrix/`. Each has:
     - a `JSRF_REPLACE*` row;
     - unit tests against hand-worked values, run on every configuration that runs tests;
     - an A/B check in the game.
   - `integration_diff` checks two things with every real replacement enabled:
     - A/B runs 60 virtual seconds of `new_game.txt` to its end. Every in-scope function with call sites is compared at least once, except those §4 lists as not reached by that script. *Amendment (execution):* the test compares each function's first call and every 64th (`--ab-every 64`, M9-D7). Comparing every call took 16 minutes on the release build (11,192,879 comparisons of the matrix functions, no difference, 2026-10-06), which the ctest timeout does not allow; that run is recorded in `game/src/matrix/README.md`.
     - The hash log matches a pristine run's to frame 4000.
5. **Builds on four targets.**
   - `win-x86-debug` and `win-x86-release`: the hybrid host. `win-x64-debug`: the core and its tests, run.
   - `scripts/portable_check.sh` runs in WSL. It configures the portable-only build (`JSRF_PORTABLE_ONLY=ON`), which holds `xmem`, `game`, `xshader`, `xgraphics` and their tests (M9-D8). It then:
     - builds and runs those tests with GCC and with Clang on Linux x86-64, with warnings as errors;
     - compiles the same libraries for ARMv7 with VitaSDK's `arm-vita-eabi-g++`, the only ARM compiler installed, with warnings as errors and without linking. *Amendment (execution):* the tests are compiled too, so header-only code such as Float4's NEON backend is compiled. On a machine without VitaSDK the step is skipped with a line saying so; it is installed on the project's machine;
     - builds and runs for AArch64 when `aarch64-linux-gnu-g++` (and, for the run, `qemu-aarch64`) is installed. Without them it skips that step and says so.
6. **Docs.**
   - AGENTS gets a "Decompiling game code" section with the rules of §2.
   - README describes the portable check and the progress tool.
   - The umbrella's §11 is amended: the ongoing decompilation runs as numbered milestones, there is no static recompilation, and the native runtime comes before the Vita.
   - `tools/decomp_progress.py` reports replaced functions and bytes of code against `symbols/functions.csv`, with a unit test. *Amendment (execution):* bytes from the `size` column rather than instructions, so the tool needs no disassembler.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M9-D1 | **No static recompilation and no translation layer.** Every original function eventually becomes hand-written C++. The hybrid host is the verification bench, never the runtime on ARM. A native build (x86-64, AArch64, ARMv7) needs 100% of the game code decompiled (umbrella §11). | The user's direction. Translated x86 cannot use NEON well, carries the x86 ABI's costs, and is not readable code. |
| M9-D2 | **The guest memory model.** All memory the game sees keeps its Xbox layout and its 32-bit addresses: structures, pointers inside them, the XBE's data sections at their addresses, and the kernel's heap. A host pointer is `base + address`. On the hybrid host the base is 0. A native build reserves one region and sets the base to its start; it reads the XBE's initialized data from the user's XBE at run time (AGENTS rule 3). Fields that hold pointers are `GuestPtr<T>` (4 bytes, `get()`, `->`, `from(T*)`), or a plain `xmem::GuestAddr` where the code does address arithmetic on them (a stride, a saved stack). Function parameters and locals are host pointers (`T*`). Little-endian is checked at compile time. | Media files and saves hold 32-bit pointers and offsets. Layouts stay checkable against the original (`static_assert` on size and offsets). The same guest addresses make a native run's hash log comparable with a hybrid one. Translation is one add, which ARM and x86-64 addressing modes absorb. |
| M9-D3 | **Conventions belong to the hybrid layer.** A core function is a plain C++ function (or a member function, for a `__thiscall` original) with no convention keyword. MSVC x86's default is `__cdecl` and its member default is `__thiscall`, so those bind directly. A `__fastcall` or `__stdcall` original binds through a template entry with that convention, which calls the core function: `JSRF_REPLACE_FASTCALL(address, function, bytes)` and `JSRF_REPLACE_STDCALL(...)`. The entry is what the JMP and the A/B entry use; the row keeps the core function's name. | One source of truth per function. On x64 and ARM the keywords mean nothing, and M7's convention templates would collide there (every keyword names the same convention). |
| M9-D4 | **Bottom-up, closed set.** A function is decompiled only when each function it calls is already available as portable code: decompiled game code, a replacement in `xd3d8`, `xdsound` or `xapi`, or a portable C library function. So the core never calls the original, and `game::orig` exists only in the hybrid layer, for A/B. An indirect call (a virtual function or a callback) to code that is not decompiled waits for a later milestone, which adds an address-to-function registry; M9 needs none. | The core then links and its tests run on every target, at every step. The not-yet-decompiled remainder stays out of the portable build instead of becoming link errors. |
| M9-D5 | **Packed floats go through `Float4`** (`game/include/game/float4.h`), the only file in `game/` that may include an ISA header (`<xmmintrin.h>`, `<arm_neon.h>`). The backend is chosen from predefined macros: SSE on `_M_IX86`, `_M_X64` and `__SSE__`; NEON on `__aarch64__`; scalar elsewhere. `JSRF_FLOAT4_SCALAR` forces scalar. ARMv7 NEON flushes denormals to zero, so ARMv7 uses NEON only with `JSRF_FLOAT4_ARMV7_NEON` (the portable check compiles it, M9-D8); without it, ARMv7 uses the scalar backend on IEEE VFP. Decompiled code keeps the original's order of operations lane by lane, so the result is bit-identical to the SSE original. | SSE `mulps`, `addps` and `subps` are IEEE single-precision operations per lane, like NEON on AArch64 and like scalar `float`. One small type gives native SIMD on both ISAs without intrinsics in the game code. |
| M9-D6 | **Floating-point exactness rules.** (a) The game library and its tests build without contraction into fused multiply-add, which would round once instead of twice: GCC and Clang `-ffp-contract=off`, and MSVC `/fp:precise`, which does not contract (VS 2022 17.0 and later). *Amendment (final review):* MSVC x86 uses `/fp:strict` instead. Under `/fp:precise` it compiled a float `a * b + c` to x87 `FLD`, `FMUL`, `FADD` with no rounding in between (excess precision, found by the contraction test in the release build); `/fp:strict` rounds each operation, which through the x87 at 53 bits is the correctly rounded float result. The options apply to the core, `game_hybrid` and the game tests only. No fast-math. `FLT_EVAL_METHOD == 0` is checked, which rules out an x87 build of the core. (b) SSE scalar and packed code becomes `float` arithmetic in the original's order. (c) **The x87 runs at 53-bit precision.** `_cinit` calls 0x0017DB1E, which is `_controlfp(_PC_53, _MCW_PC)` (through the initializer at 0x0022ED2C → 0x0017BF79), and no game code loads the control word (a census of the XBE found `fldcw` only in the CRT's `_controlfp` and its math error paths). So a value the original keeps on the x87 stack is a `double` in C++, and a value it stores with `FST`/`FSTP dword` is rounded to `float` there. A single +, −, ×, ÷ or √ of two floats may be written in `float`: rounding it to double first gives the same result, because 53 ≥ 2·24+2. (d) `minss` and `maxss` are written as `a < b ? a : b` and `a > b ? a : b` in the instruction's operand order, which reproduces their NaN and signed-zero results; `std::min` and `std::max` do not. (e) Conversions to integer use named helpers that reproduce x86's out-of-range result 0x80000000 (ARM saturates instead). They are added when a function needs one; MMATRIX needs none. (f) Approximate reciprocals (`rcpss`, `rsqrtss`) and transcendentals (`fsin`, `fpatan`, the CRT's `sin`) give results that depend on the CPU. Each goes through a `game::math` seam whose portable implementation is decided by the first function that needs it. M9 decompiles none (§4). (g) NaN payloads and signalling NaNs are outside the base contract. M15-D13 extends ordinary scalar/Float4 and translated SSE arithmetic with operand priority, quieting and negative FP indefinite because title heap hashes contain invalid-result NaNs; estimates retain their separate M10/M15-D12 rules. | These are the rules under which C++ reproduces the original bit for bit. They keep A/B and lockstep exact, and leave the code free to be vectorised later without changing results. |
| M9-D7 | **A/B footprints.** A row may declare its footprint: a function that computes, from the call's ECX, EDX and stack dwords, the memory regions the function writes outside the game globals (the current matrix, an output vector). The harness snapshots, compares and restores those regions together with the globals. A row with a footprint may take pointers, which amends M7-D5's refusal. `due` compares a row's first call and then every nth one (M7 compared the nth, 2nth, ...), so every function the run reaches is compared at least once. | MMATRIX writes the matrix stack, which is heap memory, and output vectors. Without the regions the original's write would be applied twice and never compared (M7-D5). |
| M9-D8 | **The portable-only build.** `JSRF_PORTABLE_ONLY=ON` lifts the root CMake file's MSVC requirement. It adds only the portable targets (`xmem`, `game`, `xshader`, `xgraphics`) and a `jsrf_portable_tests` executable with their tests. Their MSVC-only flags are put behind `$<CXX_COMPILER_ID:MSVC>`. The GCC and Clang flags are `-Wall -Wextra -Werror -ffp-contract=off`. A CMake toolchain file per cross target lives in `cmake/toolchains/`. WSL already has CMake 3.28, Ninja, GCC 13, Clang 18 and VitaSDK; nothing is downloaded. | Proves on every change that the core and its tests do not depend on MSVC, Windows, x86 or 32-bit pointers. The other libraries join the portable build in later milestones (umbrella §11). |
| M9-D9 | **Three checks for every decompiled function.** (1) A/B in the game: bit-exact results and memory. (2) Lockstep: a run with every real replacement keeps the pristine hash log. (3) Unit tests from hand-worked values, run natively on each target. A function that the scripted runs never reach has only (3) and (2), and §4 lists it. | A/B and lockstep prove equivalence with the original; the unit tests prove the portable build computes the same thing on every ISA. |

## 3. Layout

```
libs/xmem/include/xmem/guest.h        GuestAddr, set_base/base, host<T>(), guest(), GuestPtr<T>
game/include/game/float4.h            Float4 (SSE / NEON / scalar), Float4Scalar
game/include/game/global.h            game::global<T>(address): a game global through xmem
game/src/rng.{h,cpp}                  the RNG (M7), now portable
game/src/matrix/*.{h,cpp}             MMATRIX
game/hybrid/include/game/hybrid/...   replacements.h, ab.h, orig.h, call_regs.h, bindings.h
game/hybrid/src/...                   replacements.cpp (the table), ab.cpp, matrix_footprints.cpp
tests/xmem/, tests/game/              portable tests (every configuration)
tests/game_hybrid/                    the table, A/B and orig tests (x86 only)
cmake/portable.cmake                  the portable-only build
cmake/toolchains/*.cmake              armv7-gcc (VitaSDK's GCC, compile-only), aarch64-linux-gnu
scripts/portable_check.sh             the WSL check (criterion 5)
tools/decomp_progress.py              replaced functions and bytes against functions.csv
```

## 4. MMATRIX

MMATRIX is a section of the XBE (0x001BA8A0–0x001BBAA2, 41 functions, 1,202 instructions). It is a hand-written matrix stack, much like Sega's Ninja library:
- The dword at 0x00264C04 points to a cell whose first dword is the current matrix's address.
- Matrices are 4×4 floats in rows (64 bytes, 16-byte aligned), with the translation in row 3.
- Angles are 16-bit binary angles. They index a 4,096-entry table of (sin, cos) float pairs, whose address is at 0x00264BA4, by `(angle >> 1) & 0x7FF8`.

The functions take their arguments in ECX and EDX (fastcall), or as floats on the stack (cdecl). They return nothing, except the current-matrix getter, which returns it in EAX. A static scan of every call site found no caller that uses a register the convention does not define. The few hits were `push ecx` used to reserve stack space.

**In scope (36).** The integer and exact-SSE functions:
- 0x001BA8A0 load identity;
- 0x001BA8F0 load from a matrix;
- 0x001BA950 store to a matrix;
- 0x001BA9B0 current matrix;
- 0x001BA9C0 push;
- 0x001BAA00 push identity;
- 0x001BAA50 pop;
- 0x001BAA60 translate (x, y, z);
- 0x001BAAA0 translate by a vector;
- 0x001BAAE0 translate by a negated vector;
- 0x001BAB20 transform a point (a null input gives row 3);
- 0x001BABA0 transform a strided array of points;
- 0x001BAC00 transform a vector;
- 0x001BAC50 rotate by Z, Y, X angles;
- 0x001BAC70 the rotation built from an angle and an axis;
- 0x001BADB0 multiply on the left;
- 0x001BAE90 multiply on the right;
- 0x001BB230, 0x001BB270, 0x001BB2B0 scale;
- 0x001BB2E0, 0x001BB330, 0x001BB380 rotate about one axis;
- 0x001BB3D0 reset the rotation part;
- 0x001BB410 get the translation;
- 0x001BB430 set the translation (a null input clears it);
- 0x001BB5E0, 0x001BB630, 0x001BB650, 0x001BB670;
- 0x001BB750 and 0x001BB780, which save and restore the stack;
- 0x001BB7C0 quaternion to matrix;
- 0x001BB960, 0x001BB980, 0x001BB9A0.

Each one's exact behaviour, its convention and its call sites are recorded in its source comment, from the disassembly. Execution may move a function to the deferred list if its disassembly shows something above (a register input, an approximation) that this survey missed; the plan's ledger says so.

**Deferred**, with the reason:
- 0x001BAF70 (a look-at): `rsqrtss` and `rcpss` (M9-D6 f).
- 0x001BB460: `rcpss`, and an XMM register input.
- 0x001BB690 and 0x001BB720 (stack create and destroy): they call the allocator at 0x00145A2F and 0x00145A5D, which are not decompiled (M9-D4).
- 0x001BB9C0: it calls the `fpatan` helpers 0x0014C770 and 0x0014C7D0 (M9-D6 f).

**Not reached:**
- 0x001BA9B0 has no direct call site.
- Any other in-scope function with no comparison in the A/B run relies on its unit tests and lockstep. It is listed in `kNotReached` in `tests/integration/test_diff.cpp`, which the test checks against, and in `game/src/matrix/README.md`, with its call-site count. *Amendment (execution):* the list lives in the test's code, which the README cites, instead of a README table the test would parse.

## 5. Execution order

1. `xmem` with tests; `game` split into core and hybrid; the RNG ported; the hybrid host sets base 0.
2. Convention bindings (`JSRF_REPLACE_FASTCALL`, `JSRF_REPLACE_STDCALL`) with tests.
3. `Float4` with the backend-against-scalar test.
4. The portable-only build, toolchain files and `scripts/portable_check.sh`; `win-x64-debug` builds the core.
5. A/B footprints and the first-call `due` rule.
6. MMATRIX, in groups: the stack (load, store, push, pop, identity), then translate and scale, transforms, rotations, multiplies, then the rest. Each group has unit tests, rows with footprints, and an A/B run.
7. `integration_diff` covers every real replacement; `tools/decomp_progress.py`.
8. Docs (AGENTS, README, umbrella), full suite on both presets plus the portable check, final review, PR.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | An SSE function's operand order is misread, so a lane differs in its last bit. | A/B compares every call bit for bit; the unit tests use values whose products round. |
| R2 | A/B with every call compared is slow (each comparison copies the game globals, about 600 KB, three times). | `--ab-every` sampling, with the first call always compared (M9-D7). `integration_diff` picks the largest n that still compares each reached function. |
| R3 | The original stores the address of one of its stack locals into guest memory. A host-stack local cannot be expressed as a guest address on x64. | No MMATRIX function does. The first function that does gets a guest stack-frame helper (a later milestone). |
| R4 | No ARM machine runs the tests. | Compile checks for ARMv7 and AArch64 now. AArch64 tests run under `qemu-aarch64` once installed (a download that needs the user's permission). |
