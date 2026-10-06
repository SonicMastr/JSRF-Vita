# M9 Portable Game Code Implementation Plan

> **For agentic workers:** executed inline by the main session (AGENTS "How work is organised"). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Decompiled game functions become ISA-agnostic C++17. They are verified against the original on the hybrid host and build natively for x86-64 and ARM. MMATRIX, the game's SSE matrix stack, is the first subsystem decompiled that way.

**Architecture:**
- `libs/xmem` translates 32-bit guest addresses through one base; the hybrid host's base is 0.
- `game` (portable core) holds plain C++ functions, with packed floats in `Float4`.
- `game_hybrid` (x86 Windows only) binds them to the original conventions and holds the replacement table, A/B entries, A/B footprints and `game::orig`.
- A portable-only CMake mode builds the core with GCC and Clang in WSL and cross-compiles it for ARMv7 (and for AArch64 when that toolchain is installed).

**Tech stack:** C++17 (core), C++20 (host and tests), MSVC 14.51 x86 and x64, GCC 13, Clang 18, VitaSDK GCC 15 (compile-only), CMake 3.28, Ninja, doctest.

**Spec:** `docs/superpowers/specs/2026-10-06-m9-portable-game-code-design.md`

## Global constraints

- AGENTS rules 1-6:
  - readable code, with source-cited comments;
  - no game data in the repository;
  - test first;
  - warning-free;
  - README kept current.
- The core (`game/src`, `game/include`, `libs/xmem`) contains:
  - no inline asm;
  - no `__cdecl`, `__stdcall`, `__fastcall` or `__thiscall`;
  - no `<windows.h>`;
  - no intrinsics outside `game/include/game/float4.h`.
- Floating point (M9-D6):
  - GCC and Clang use `-ffp-contract=off`, with no fast-math;
  - MSVC uses `/fp:precise` (its default);
  - `FLT_EVAL_METHOD == 0` is static-asserted in the core;
  - the original's operation order is kept lane by lane.
- `JSRF_REPLACE*` rows carry the original's own first bytes from the XBE (at least 5).
- Builds:
  - each preset builds in its own PowerShell process through `scripts/build.ps1`;
  - the portable check runs in WSL through `scripts/portable_check.sh`.
- Commits:
  - `git -c user.email="jaylon@kobo.io" commit`, ending with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`;
  - never `git add -A`.

---

### Task 1: `libs/xmem`

**Files:**
- Create: `libs/xmem/CMakeLists.txt`
- Create: `libs/xmem/include/xmem/guest.h`
- Create: `tests/xmem/test_guest.cpp`
- Modify: root `CMakeLists.txt` (add_subdirectory before the others)
- Modify: `tests/CMakeLists.txt`

**Interfaces (produced):**
```cpp
namespace xmem {
using GuestAddr = uint32_t;
void set_base(uintptr_t base);            // host address of guest address 0
uintptr_t base();
template <typename T> T* host(GuestAddr address);    // base + address
GuestAddr guest(const void* pointer);                // pointer - base; aborts if it does not fit 32 bits
template <typename T> class GuestPtr {               // 4 bytes, trivially copyable
  public:
    GuestPtr() = default;
    static GuestPtr from(T* pointer);                // nullptr -> 0
    GuestAddr address() const;
    T* get() const;                                  // 0 -> nullptr
    T* operator->() const;
    T& operator*() const;
    explicit operator bool() const;
};
}
```

- [ ] Write `tests/xmem/test_guest.cpp`. It checks:
  - round trips at base 0 and at a heap buffer's base;
  - that null maps to address 0 and back;
  - `sizeof(GuestPtr<T>) == 4` and `alignof == 4`;
  - `GuestPtr` inside a `static_assert`ed Xbox-layout struct;
  - that `guest()` of a pointer below the base aborts. It does not test this with a death test (doctest has none); instead `guest_fits(pointer)` returns false.
- [ ] Implement `guest.h` as header-only, with the base an `inline uintptr_t` variable. The little-endian check is a `static_assert` through `__BYTE_ORDER__` on GCC and Clang (MSVC targets are little-endian).
- [ ] Build `win-x86-debug` and `win-x64-debug`, then run `jsrf_tests --test-case="xmem*"`.
- [ ] Commit: "xmem: 32-bit guest addresses through one base (spec M9-D2)".

### Task 2: Split `game` into a portable core and `game_hybrid`

**Files:**
- Move: `game/include/game/{ab.h,call_regs.h,orig.h,replacements.h}` → `game/hybrid/include/game/hybrid/`
- Move: `game/src/{ab.cpp,replacements.cpp}` → `game/hybrid/src/`
- Delete: `game/include/game/guest.h` and `game/src/guest.cpp`. Create `game/include/game/global.h` (`game::global<T>(GuestAddr)` = `*xmem::host<T>(address)`).
- Modify: `game/src/rng.{h,cpp}` to drop `__cdecl`.
- Modify: `game/CMakeLists.txt` so that `game` is built by every preset and `game_hybrid` only when `JSRF_BUILD_HOST`.
- Modify: host includes (`host/boot.cpp`, `host/patch/ab_harness.h`, `host/patch/game_replacements.h`), and change `boot.cpp` so it calls `xmem::set_base(0)` instead of `game::set_image`.
- Move: `tests/game/test_{replacements,orig,ab}.cpp` → `tests/game_hybrid/`. `tests/game/test_rng.cpp` uses a `GuestMemory` fixture (`tests/game/guest_memory.h`: a zeroed buffer covering guest [lo, hi), with `set_base(buffer - lo)` and the base restored on destruction).
- Modify: `tests/CMakeLists.txt` so that `tests/game` is in every preset and `tests/game_hybrid` is x86 only.
- Modify: the root `CMakeLists.txt` so that `add_subdirectory(game)` is unconditional, while the hybrid part stays behind `JSRF_BUILD_HOST` inside `game/CMakeLists.txt`.

- [ ] Move the files (`git mv`) and fix the includes. Change the RNG test to the fixture, written first, and watch it fail to compile without `global.h`.
- [ ] Build both presets and run the unit tests. On x86, also run `integration_diff`, which checks that the RNG rows still patch and A/B.
- [ ] Commit: "game: a portable core and an x86-only hybrid layer (spec M9-D2, D3)".

### Task 3: Convention bindings

**Files:**
- Create: `game/hybrid/include/game/hybrid/bindings.h`
- Modify: `game/hybrid/include/game/hybrid/replacements.h` (macros)
- Test: `tests/game_hybrid/test_bindings.cpp`

**Interfaces:**
```cpp
namespace game::detail {
template <auto F> struct Fastcall;   // R(*)(A...) -> static R __fastcall entry(A...)
template <auto F> struct Stdcall;    // R(*)(A...) -> static R __stdcall entry(A...)
}
#define JSRF_REPLACE_FASTCALL(address, function, bytes)  // row named #function, function = &Fastcall<&function>::entry
#define JSRF_REPLACE_STDCALL(address, function, bytes)
```

- [ ] Write the test first. A core function `int sum3(int*, int, int)` is bound by fastcall. The test checks:
  - `make<decltype(&Fastcall<&sum3>::entry)>` gives `Convention::Fastcall`, 3 argument dwords and `takes_pointers`;
  - calling the entry through a `__fastcall` pointer returns the sum;
  - the row's name is "sum3".
  It also checks a stdcall binding the same way.
- [ ] Implement it, then run the `game_hybrid` tests.
- [ ] Commit: "game_hybrid: fastcall and stdcall bindings for portable functions (spec M9-D3)".

### Task 4: `Float4`

**Files:**
- Create: `game/include/game/float4.h`
- Test: `tests/game/test_float4.cpp`

**Interfaces:**
```cpp
namespace game {
struct Float4Scalar { float v[4]; ... };       // always available, the reference
class Float4 {                                // SSE / NEON / scalar backend
  public:
    static Float4 load(const float* p);       // 4 floats, any alignment
    void store(float* p) const;
    static Float4 splat(float x);
    template <int Lane> float lane() const;
    friend Float4 operator+(Float4, Float4);
    friend Float4 operator-(Float4, Float4);
    friend Float4 operator*(Float4, Float4);
};
const char* float4_backend();                  // "sse", "neon", "scalar"
}
```

- [ ] Write the test first. Over a fixed list of bit patterns and 10,000 values from a seeded LCG (finite values, ±0, ±inf, denormals, but no NaN, since payloads are out of contract), every operation of `Float4` must equal `Float4Scalar` bit for bit. The test also checks load and store at an odd offset, and lane access.
- [ ] Implement it, with `static_assert(FLT_EVAL_METHOD == 0)` there. Commit: "game: Float4 with SSE, NEON and scalar backends (spec M9-D5)".

### Task 5: The portable-only build and the WSL check

**Files:**
- Modify: root `CMakeLists.txt`. Add `option(JSRF_PORTABLE_ONLY)`. When it is ON, skip the MSVC check, SDL, the Windows compile options and every non-portable `add_subdirectory`, and add `-Wall -Wextra -Werror -ffp-contract=off` for GCC and Clang.
- Modify: `libs/xshader/CMakeLists.txt` so its `/O2` is used for MSVC only.
- Modify: `tests/CMakeLists.txt` to add `jsrf_portable_tests` (test_main, xmem, game, xshader and xgraphics tests). In the full build these tests stay in `jsrf_tests`.
- Create: `cmake/toolchains/arm-vita-eabi.cmake` (compile-only: `CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY`, with `JSRF_FLOAT4_ARMV7_NEON` and `-mfpu=neon`).
- Create: `cmake/toolchains/aarch64-linux-gnu.cmake`.
- Create: `scripts/portable_check.sh`.
- Modify: `game/CMakeLists.txt` to add `/fp:precise` explicitly on MSVC, and `-ffp-contract=off` elsewhere as a PUBLIC compile option, so tests get it too.

- [ ] Write the script. It runs these steps, stops at the first failure, and prints `portable check: passed` at the end:
  1. configure, build and run with GCC into `build/linux-gcc`;
  2. the same with Clang into `build/linux-clang`;
  3. ARMv7: configure with the toolchain and build the `xmem`, `game`, `xshader` and `xgraphics` libraries;
  4. AArch64 if `aarch64-linux-gnu-g++` is on PATH, running the tests if `qemu-aarch64` is;
- [ ] Run it, and fix what GCC and Clang warn about in these libraries.
- [ ] Commit: "Portable-only build: the core with GCC and Clang on Linux, compiled for ARMv7 (spec M9-D8)".

### Task 6: A/B footprints and the first-call rule

**Files:**
- Modify: `game/hybrid/include/game/hybrid/replacements.h`. Add `Footprint` (up to 8 `{GuestAddr address; uint32_t size;}` regions) and `FootprintCall` (ECX, EDX and the stack dwords), and a field on the row, `void (*footprint)(const FootprintCall&, Footprint&)`. The macros `JSRF_REPLACE_FASTCALL_WRITES(address, function, bytes, footprint)` and so on set it.
- Modify: `host/patch/ab_harness.cpp`. `due` becomes `(calls - 1) % every == 0`. `run_original` computes the footprint from its arguments before the call, then snapshots and restores the globals plus those regions. `compare` checks those regions after the globals. `refusal` allows `takes_pointers` when the row has a footprint.
- Test: `tests/host/test_ab_harness.cpp`. The first call is compared; a pointer function with a footprint is accepted, and one without is refused; a replacement that writes a wrong value inside its footprint is caught (exit path through `config.stop`), while one that writes the same value passes and the original's write is not applied twice.

- [ ] Write the tests first, then implement and run them.
- [ ] Commit: "A/B: footprints for writes outside the game globals, and the first call compared (spec M9-D7)".

### Tasks 7-10: MMATRIX

The common shape of each group:
- [ ] Read each function's disassembly (`dis_range.py` in the scratchpad, or Ghidra's `disassemble_function`, read-only), and its call-site count.
- [ ] Write unit tests in `tests/game/test_matrix_*.cpp` from hand-worked values on a `GuestMemory` fixture. The fixture holds the stack cell at 0x00264C04 and a matrix stack block in guest heap space (0x10000000). For rotations it also holds a sin/cos table built in the test from `std::sin`/`std::cos` at chosen indices: the values are the test's own, not the game's.
- [ ] Implement in `game/src/matrix/`. Each function's comment gives its address, its convention, what it does, and every ordering subtlety: which rows are read before which are written, and the operation order per lane.
- [ ] Add the rows (bindings plus footprints) to `game/hybrid/src/replacements.cpp`, with bytes from the XBE.
- [ ] Build x86, then A/B in the game:

  ```
  jsrf.exe --deterministic --unpaced --hidden-window --mute --run-for 60 --input-script tests/integration/inputs/new_game.txt --ab <the group's names> --ab-every 1
  ```

  This must exit 0. Record each function's comparison count in the ledger.
- [ ] Run the portable check and commit.

Groups:
- **Task 7, the stack:**
  - 0x001BA8A0 load identity, 0x001BA8F0 load, 0x001BA950 store, 0x001BA9B0 current;
  - 0x001BA9C0 push, 0x001BAA00 push identity, 0x001BAA50 pop;
  - 0x001BB3D0 reset rotation, 0x001BB410 get translation, 0x001BB430 set translation;
  - 0x001BB750 save, 0x001BB780 restore.
- **Task 8, translate, scale and transforms:**
  - translate: 0x001BAA60, 0x001BAAA0, 0x001BAAE0;
  - scale: 0x001BB230, 0x001BB270, 0x001BB2B0;
  - transforms: 0x001BAB20, 0x001BABA0, 0x001BAC00.
- **Task 9, rotations and multiplies:**
  - rotations: 0x001BB2E0, 0x001BB330, 0x001BB380, 0x001BAC50, 0x001BAC70;
  - multiplies: 0x001BADB0, 0x001BAE90.
- **Task 10, the rest:** 0x001BB5E0, 0x001BB630, 0x001BB650, 0x001BB670, 0x001BB7C0, 0x001BB960, 0x001BB980, 0x001BB9A0.

### Task 11: `integration_diff` over every real replacement; the progress tool

**Files:**
- Modify: `tests/integration/test_diff.cpp`. The A/B run lists every real replacement, with the smallest `--ab-every` that finishes within the test's timeout. It parses the summary and requires a count above zero for every row except those in its `kNotReached` list, which `game/src/matrix/README.md` cites (ruling: code, not a parsed README table).
- Create: `tools/decomp_progress.py` and `tools/test_decomp_progress.py`, plus a ctest. The tool parses the `JSRF_REPLACE*(0x...` rows (planted rows are excluded) and prints the functions and instructions replaced, against the `game` rows of `symbols/functions.csv`. The instruction count is the sum of each replaced function's size in bytes, with no disassembler needed; it is reported as "bytes of game code".

- [ ] Write the tests first, then implement them, run `integration_diff`, and commit.

### Task 12: Docs, full suite, review, PR

- [ ] AGENTS: a "Decompiling game code (M9)" section, with the rules of spec §2 in short form and the workflow of Tasks 7-10.
- [ ] README: the portable check (how to run it, what it needs) and the progress tool.
- [ ] Umbrella: amend §11 with the M9 row and the ongoing plan, D1 (no static recompilation), and the Vita gate.
- [ ] Run the full suite on `win-x86-debug`, `win-x86-release` and `win-x64-debug`, plus `scripts/portable_check.sh`.
- [ ] Final review by `sdd-reviewer` (opus), then one fix round, the PR and the merge.
