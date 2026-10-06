# M7: Diff-test harness — Design

- **Date:** 2026-10-05
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work runs inline (AGENTS "How work is organised").
- **Parent spec:** the umbrella `2026-10-01-jsrf-decomp-architecture-design.md`.
  - Milestone M7 (§11): *a planted bad replacement is caught and auto-bisected.*
  - §6.4: `JSRF_REPLACE`, `ORIG`, and a toggle file.
  - §10: A/B mode per function, and lockstep replay with auto-bisection.
  - D3: differential testing in place of byte matching.
- **Starting point:** M6 is merged.
  - Kernel exports and XDK functions are replaced through `host::patch::Registry`.
  - Game code is patched only by the byte-checked `symbols/game_patches.csv` (M4b-D6).
  - Deterministic mode (M4b) gives per-frame hashes of the game's state, `--hash-compare`, `--dump-frame` and `tools/lockstep_diff.py`.

## 1. Goal and exit criteria

**Goal.** Decompiled game functions replace the originals one at a time, and two independent checks catch a wrong replacement:
- **A/B:** every Nth call runs both the original and the replacement on the same state and compares what they did.
- **Lockstep:** a run with replacements is hash-compared against a pristine run, and on divergence a tool bisects the enabled set to the culprit.

**Exit criteria.**
1. **The replacement mechanism.**
   - `game/` holds the decompiled functions; each registers with `JSRF_REPLACE(address, function, bytes)`, whose convention comes from the function's type (M7-D2).
   - At boot, the host checks each function's first bytes against the registration and patches a JMP over the original.
   - `--replacements <file>` lists the replacements to enable or disable (default: every non-planted one).
   - `game::orig<F>(address)(arguments...)` (`game/orig.h`) calls a game function by address with the convention F names, through `xkrnl::call_guest_regs`.
   - The log names how many game functions were replaced.
2. **First replacements:** the game's RNG.
   - `rng_seed` (0x0014C2A0), `rng_next15` (0x0014C2B0) and `rng_next_unit` (0x0014C2D0, which returns its float in ST0).
   - Each has a unit test against hand-worked values and an A/B run in the game. *Amendment (final review):* `integration_diff` runs the A/B check of all three with `--ab-every 1`; the New Game run never calls `rng_next15` (criterion 5), so its in-game A/B compares nothing, and its correctness rests on its unit test and on sharing `rng_next_unit`'s LCG step.
3. **A/B mode.** `--ab <name>[,<name>...] [--ab-every <n>]` needs `--deterministic`.
   - Every nth call of a listed replacement runs the original first, on a snapshot, then restores the snapshot and runs the replacement.
   - The snapshot covers the game globals (`0x1EB760`–`0x27E074`, M4b's `game_globals`); see M7-D5 for a registration's own regions.
   - The two runs' return registers (EAX, EDX, ST0) and memory are compared. A difference stops the run with exit code 5 and a line naming the function, the call number and the first differing address or register.
4. **Auto-bisection.** `tools/bisect_replacements.py` takes a pristine reference hash log and a replacement list, and runs deterministic `--hash-compare` runs over halves of the enabled set until one replacement is left. It prints `culprit: <name>`.
5. **The planted bad replacement.** `planted_rng_next_unit` is a deliberately wrong `rng_next_unit` (multiplier 0x56). `rng_next_unit` is the generator the run exercises: a count found over 131,000 calls in the first 120 virtual seconds, and none of `rng_next15`. It is registered but enabled only when a replacements file names it.
   - `integration_diff` (new ctest) enables it among the real replacements.
   - The A/B run must stop at it with exit code 5.
   - The bisection must print `culprit: planted_rng_next_unit`.
   - A run with only the real replacements must match the pristine hash log to frame 4000.
6. **Builds and docs.** All presets build warning-free and every test passes. README, AGENTS (a "Replacing a game function" workflow) and the umbrella status are updated.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M7-D1 | **`game/` is a C++17 library** at the top of the dependency graph. It is compiled for x86 only while the hybrid host is the only runner. Its functions take and return guest values: 32-bit pointers to Xbox-layout structures, read in place. | Umbrella §5.2 (game → libs). The Vita is also a 32-bit target, so the layouts carry over. |
| M7-D2 | **A registration names the address, the C++ function and the first bytes**, like `game_patches.csv`: `JSRF_REPLACE(0x0014C2B0, rng_next15, "A18CE52200")`, a row of `game::replacements()` (`game/src/replacements.cpp`, one explicit table, as `xdsound::replacements()` is; statics that register themselves can be dropped by the linker from a static library). The convention and the return type come from the function's own C++ type. The host refuses to boot when the bytes differ, or when the bytes are shorter than the 5-byte JMP. | The same safety net as M4b-D6: a wrong address cannot patch the wrong code. |
| M7-D3 | **Conventions: cdecl, stdcall, thiscall, fastcall, and ST0 float returns,** which MSVC's own conventions express. A function with a custom register convention (LTCG) needs a hand-written thunk and is out of scope. *Amendment (final review):* results are void, numbers, enums or pointers (a class result goes through a hidden pointer, which is not modelled); `long double` is 8 bytes in ST0. Fastcall passes only integer, enum, pointer and reference parameters of a dword or less in ECX and EDX; floats and structures go on the stack and take no register. A reference is passed as its object's address. Arguments are at most 32 dwords, what the guest-entry stub copies. | The host is built with MSVC x86, so these match natively. |
| M7-D4 | **A/B in deterministic mode only.** The original is called by putting its first bytes back, calling it, and patching the JMP again. While the run token stays with the calling thread no other guest thread runs meanwhile; an original that waits, reaches a preemption point or moves the virtual clock (which runs due DPCs) lets other code run, so the harness counts the token's hand-offs and the clock around the call and stops the run when either moved (*amendment, final review*). The call goes through `xkrnl::call_guest_regs`, which extends `call_guest` (M4b-D13): ECX and EDX in, EAX, EDX and (for a float return) ST0 out. So the original runs on the guest stack and its registers can be compared. | No trampolines and no instruction relocation. Normal mode stays fast and A/B-free. |
| M7-D5 | **The A/B snapshot** is the game globals plus each registration's declared regions (a pointer argument and a size). The stack below the caller is not compared. *Amendment (Task 3):* M7's replacements take no pointer arguments, so registrations declare no regions yet; the declaration comes with the first replacement that writes through one. A run under A/B ends with the line `A/B: <n> comparisons (<name> <n>, ...)`. *Amendment (final review):* memory outside the regions is neither compared nor restored, so a write there by the original would happen twice (the original's, then the replacement's) and go unnoticed. Until regions are declared, `--ab` refuses a method (its `this`) and a function with a pointer or reference parameter. A function that writes through a pointer it loads from a global is not caught by that rule; its author must not put it under A/B. The comparison of a result uses only its own bytes (a `bool` or `short` original leaves EAX's upper bytes undefined); floats and doubles compare by bit pattern. The claim that callers store the declared type is checked per function (`game/src/rng.cpp` cites `rng_next_unit`'s two callers). Return values are compared as the caller receives them: EAX for 32-bit results, EAX and EDX for 64-bit ones, and ST0 rounded to the declared float or double type for floating-point ones. | Umbrella §10. Pure functions with globals and argument pointers cover the first decompilation targets. The x87 returns its extended register; callers store the declared type. |
| M7-D6 | **The replacements file** is plain text: one name per line, `-name` to disable, `#` comments. Planted replacements are never enabled by default. | Umbrella §6.4 asked for `replacements.toml`. Plain text needs no parser, the bisect tool writes it, and a TOML parser is not worth one more dependency. |
| M7-D7 | **The bisection compares hash logs.** A pristine run (`--replacements none`) writes the reference once. Each step enables half of the remaining suspects and runs `--hash-compare`; exit 3 means the culprit is among them. | It reuses M4b's comparer and exit codes. log2(n) runs. |

## 3. Execution order

1. `game/`, the registry, the byte check, the JMP patch and `--replacements`; the RNG functions with unit tests.
2. `ORIG` and the convention adapters (stdcall, thiscall, fastcall, ST0).
3. A/B mode.
4. The bisect tool and its unit tests.
5. `integration_diff`, with the planted replacement.
6. Docs.
