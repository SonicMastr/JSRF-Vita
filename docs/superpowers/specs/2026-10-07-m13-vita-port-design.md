# M13-M16: The Vita port: static recompilation with hand-optimized hot paths — Design

- **Date:** 2026-10-07
- **Status:** Accepted for implementation. The user set the direction on 2026-10-07: "The hot paths need to be extra optimized for cortex A9. We're going to go all in on a vita port right now, so buckle up, and let's get a port going." That followed my answer on how a static recompiler would fit this project (the Wiicompiled model: game code translated to portable C++ ahead of time, with hand-written replacements for what is hot).
- **Supersedes:** the umbrella's "Ongoing: game decomp" row as the route to other platforms, and spec M9-D1's "no static recompilation, no translation layer". Hand-decompiled code (M7-M12) stays, as the override layer.
- **Parent spec:** the umbrella, `2026-10-01-jsrf-decomp-architecture-design.md` §11. M9 (the portable core, `xmem`, `Float4`), M10 (the seams), M11 (kernel services) and M12 (the call graph, the register keeper) carry over unchanged.

## 1. The route to the Vita

The Vita (PS Vita, ARM Cortex-A9 MPCore at 333-444 MHz, NEON, VFPv3, 512 MB RAM, SGX543MP4+) cannot run the XBE's x86 code, and decompiling 6,053 more functions by hand before the port would take years. So the game code reaches the Vita in two layers:

1. **A recompiled baseline.** A translator (`tools/recomp/`) turns every function of the XBE that the native build runs into portable C++ ahead of time: the game's own code, and the library code the hybrid host runs natively (the CRT, XAPILIB outside the XPP section, and the XDK functions with `redirect=no`). The generated code reads and writes guest memory through `xmem` (one base pointer), keeps the x86 registers as C++ locals, and calls the same kernel and XDK replacements the hybrid host calls today. It is a mechanical translation of the game's code, so **it is never committed** (AGENTS rule 3): the build runs the translator on the user's own `default.xbe`, as it already takes the XBE for the tests.
2. **Hand-written overrides.** A function with portable C++ (the 281 of M7-M12, and every hot path after them) replaces the recompiled one at its address. The hot paths are chosen by profiling and written for the Cortex-A9:
   - NEON through `Float4`;
   - float where the original's x87 doubles are not needed;
   - work moved from the CPU to the GPU, starting with the NV2A vertex programs `xshader` interprets today;
   - the mixer in `xdsound`.

Both layers are verified the same way, against the original on the hybrid host: A/B per function, and the hash compare of whole runs.

The milestones:

| # | Milestone | Exit |
|---|---|---|
| M13 | The recompiler | Every function the native build runs is translated, and the translation compiles for x86, x64 and ARMv7. On the hybrid host, a run whose game code is entirely recompiled (with the hand-written overrides on) matches a pristine run's hash log for 120 virtual seconds, and A/B of recompiled functions over the scripts finds no difference. |
| M14 | The portable runtime | The kernel and XDK libraries reach guest memory through `xmem` and run without the XBE's x86 code. A native host (`jsrf-native`) runs the recompiled game on x64 Windows and Linux to the title, in deterministic mode, and its guest memory matches the hybrid host's frame by frame. |
| M15 | The Vita platform | `xplat`, `rhi` (vitaGL), audio and input build for the Vita. A VPK runs the recompiled game from `ux0:` to the title on a Vita (or Vita3K) at its native resolution. |
| M16 | The Cortex-A9 hot paths | Profiled on the Vita. The vertex programs and combiners run on the GPU, the mixer and the hottest game functions run in NEON-friendly C++, and the game holds its frame rate in the opening gameplay. |

This spec decides M13 in full, and sketches M14-M16 so that M13's choices fit them.

## 2. M13: the recompiler

### 2.1 Exit criteria

1. **Coverage.** `tools/recomp/recomp.py` translates:
   - every game function in `symbols/functions.csv` and `symbols/discovered_functions.csv`;
   - every library function the hybrid host runs natively;
   - the secondary entries that calls and jumps into the middle of a function need.

   Any instruction it cannot translate is listed by the tool, and the list is empty. The census of 2026-10-07 is in §4.
2. **Builds.** The generated C++ compiles warning-free (with the generated code's own warning set, §2.2 M13-D10) with MSVC x86 and x64, GCC and Clang (WSL), and VitaSDK's ARMv7 GCC.
3. **The hybrid host runs it.**
   - `--recompiled <names or all>` replaces originals by their translations: a recompiled row, the same patch, keeper and A/B machinery as a decompiled row.
   - With every game function recompiled (and the decompiled overrides on), deterministic runs of `new_game.txt`, `save_game.txt` and `load_game.txt` match pristine runs' hash logs for 120 virtual seconds, all with `--stack-scrub`.
   - Every-call A/B of the recompiled functions those scripts reach finds no difference.
4. **Tests.**
   - The translator has unit tests: Python tests on hand-assembled byte sequences, for each instruction family and for the control-flow and x87 analyses.
   - The runtime helpers have doctest unit tests on every target.
5. **Docs.** AGENTS, README, the umbrella and the area READMEs give the new route.

### 2.2 Decisions

| # | Decision | Rationale |
|---|---|---|
| M13-D1 | **The translator is Python over capstone** (`tools/recomp/`, `pip install capstone`; capstone 5). It reads the XBE, `symbols/functions.csv`, `discovered_functions.csv`, `calls.csv`, `xdk.csv` and the override table (M13-D9), and writes C++ files into the build tree (`<build>/recomp/`): one file per 64 KB of code, a dispatch table, and a manifest. CMake runs it when `JSRF_XBE` is set; without an XBE there is no recompiled code, and the hybrid host still runs the original. | The repository's tools are Python, and capstone's x86 detail (operands, the registers and EFLAGS each instruction reads and writes) is what a translator needs. The census used the same decoder. Generation runs once per XBE and takes seconds. |
| M13-D2 | **A function becomes one C++ function over a CPU context.** `void f_0003CA20(Cpu& c)`:<br>- loads the eight general registers it uses from `c` into locals;<br>- runs its blocks as straight-line C++ with `goto` between labels;<br>- stores the registers back before every call and every exit, and reloads them after a call.<br><br>The compiler then keeps them in host registers. `Cpu` (`game/include/game/recomp/cpu.h`) holds:<br>- EAX-EDI;<br>- the direction flag;<br>- the x87 stack (M13-D5) and its control word;<br>- XMM0-7 as `Float4` and MXCSR;<br>- the thread's `fs` base. | Locals give the register allocation the user asked for. Syncing at calls keeps every register a caller might hold across a call, which the game's whole-program optimization relies on (spec M12-D13). |
| M13-D3 | **Guest memory is reached only through `xmem`.** Every load and store is `game::recomp::load32(addr)` and the like, which `memcpy` from `xmem::host(addr)`: little-endian and unaligned, as x86 allows. On the Vita the base is a register, and ARM's register-offset addressing makes each access one instruction.<br><br>The guest stack stays in guest memory: `push` and `pop` are stores and loads at `ESP`. A call pushes the original's own return address (the address after the `CALL`), so a function that reads or rewrites its return address (`__SEH_prolog`, `_alloca_probe`) sees what the original saw. | Faithful by construction: no stack slot changes meaning, so the stale-stack reads of M11-D8 behave as in the original. Promoting stack slots to locals is a later optimization for hot functions, by override. |
| M13-D4 | **Flags are locals the compiler prunes.** Each instruction that sets flags stores the flags it defines into local `bool`s (CF, ZF, SF, OF, PF; AF only where read), computed from its operands and result. Each instruction that reads flags reads the locals. `cmp`/`test` followed by `jcc` folds to a plain comparison after optimization.<br><br>Flags are dead across calls and returns: MSVC's code never reads them there, and the census found no exception. The translator checks this and stops if one is read before it is defined. | Simple and exact. The optimizer removes the stores no instruction reads. |
| M13-D5 | **The x87 stack is resolved statically per function.** A dataflow pass gives each x87 instruction its stack depth:<br>- the stack is empty at function entry and at calls (MSVC's x86 ABI);<br>- a call to a function whose returns leave one value adds one;<br>- an indirect call adds one when the code after it pops more than it pushed.<br><br>Then ST(i) are `double` locals, and `fxch` and pops are renames. A function where the depth is not one number on every path keeps a dynamic stack in `Cpu` instead, and the tool reports it.<br><br>Precision: the game runs the x87 at 53 bits (CRT `_controlfp(_PC_53)`, 0x0017DB1E), which `double` reproduces except for x87's wider exponent at overflow and underflow. The control word is kept in `Cpu`; `fldcw` that sets a rounding mode other than nearest is honoured by the helpers for `fistp`, `frndint` and `fist`. `fnstsw` builds C0, C2 and C3 from the last comparison. Transcendentals (`fsin`, `fcos`, `fsincos`, `fpatan`, `fptan`, `f2xm1`, `fyl2x`, `fscale`, `fsqrt`) go through `game::x87` (M10-D2): exact on the hybrid host, portable elsewhere. | x87 is 23,382 of the game's instructions. Static depths put them in VFP registers on the Cortex-A9; a dynamic stack in memory would cost a load, an index and a store per operation. |
| M13-D6 | **SSE maps onto `Float4` and `float`.**<br>- Packed single-precision instructions become `Float4` operations (SSE on x86, NEON on ARM, spec M9-D5).<br>- Scalar ones work on lane 0.<br>- `rcpss`, `rsqrtss`, `rcpps` and `rsqrtps` go through M10-D1's estimates.<br>- `cvttss2si` and `cvtss2si` go through `game/convert.h` (M10-D3).<br>- `minss`/`maxss` keep their operand-order rule.<br>- `movaps` faults on a misaligned address, as the original would. | One abstraction, already verified bit for bit on every target. |
| M13-D7 | **Control flow.**<br>- A direct `call` becomes a C++ call of the target's function.<br>- A `jmp` to another function's entry is a tail call (`return f(c);`).<br>- `jmp [table + reg*4]` is a C++ `switch` over the table's entries that lie in the function, read from guest memory at run time; an unknown target stops the run.<br>- `call reg` and `call [mem]` go through `game::recomp::call_indirect(c, target)`. It looks the guest address up in the dispatch table (every entry point, M13-D1) and stops the run on an address with no entry.<br>- A call or jump into the middle of a function gets a secondary entry: a C++ function translated from that address, sharing nothing with its parent. | Every entry point is known (M12-D2), so an indirect call needs no fallback. Secondary entries keep C++'s structure without computed gotos. |
| M13-D8 | **Calls out of game code.**<br>- A call through the kernel thunk table (`call [0x001C3F60+n*4]`, 120 imports) becomes a call of the kernel import's adapter.<br>- A call to an XDK function with a registered replacement (`xd3d8`, `xdsound`, `xapi`) becomes a call of that replacement's adapter.<br><br>On the hybrid host an adapter is a binding that calls the host function with real x86 registers, as the guest does today. On the native host (M14) it reads the arguments from `Cpu` and the guest stack, by the convention and signature in the library's table. | The libraries are already native C++; the recompiled code calls them, and only the adapters differ per host. |
| M13-D9 | **Overrides by address.** The decompiled functions' rows (`game/hybrid/src/rows/`) move to a portable form: each area's rows become an X-macro list (`game/overrides/<area>.inc`) of address, function, convention and bytes. The hybrid build expands it into the existing row tables, footprints and lockstep reasons included. The recompiled build expands it into context adapters: `void o_00039BE0(Cpu& c)` reads `this`, the stack arguments and the convention's registers, calls the portable function, and writes EAX, EDX or ST0 and the popped stack. The translator emits calls to `o_` functions instead of translating an overridden address. | One list for both builds. A hot path written by hand replaces its translation everywhere the moment its row exists. |
| M13-D10 | **The generated code builds as one static library per target** (`game_recomp`). It has its own warning set: the translation is mechanical and sometimes reads a local it just wrote, so `-Wno-unused-*` and MSVC's C4102 (unused label) are off for it alone. It builds with `/O2` (`-O2` elsewhere), and with `-fno-strict-aliasing` because guest memory is reached at every type. | Readable output matters less than the readable translator: the generated C++ is never committed and never edited. |
| M13-D11 | **Recompiled rows on the hybrid host.**<br>- For each recompiled function the host writes an entry stub. The stub stores all eight registers, XMM0-7 and the guest ESP into the thread's `Cpu` (found through a host TLS slot), calls the translation through the deterministic guest-entry stub, restores the registers from `Cpu`, and returns to the guest's return address with the `ESP` the translation left.<br>- The row then goes through the keeper (M12-D13) like any other.<br>- `--recompiled` chooses the set: `all`, or names (`f_0003CA20`).<br>- A/B compares a recompiled row with its original as it compares a decompiled one. Its footprint is the guest stack below the call plus every guest page the translation wrote, recorded by the write helpers while A/B runs. | The strongest check there is: each translated function runs beside the original on the same state, on real game data. The write log gives every recompiled row an exact footprint, so A/B needs no hand-written ones. |
| M13-D12 | **What is not translated.**<br>- C++ exception unwinding: a `_CxxThrowException` or `RtlRaiseException` stops the run (spec M12-D7).<br>- `int3`, `hlt`, `in`, `out`, `wbinvd`, `cli`/`sti`, `iretd` and the other privileged instructions in XDK code the game never runs: each becomes a stop with its address.<br>- `rdtsc` reads the kernel's virtual clock (as `QueryPerformanceCounter` does, M3a §4.6). | The census (§4) shows where each one is. None is on a path the scripts reach. |

### 2.3 Layout

```
tools/recomp/recomp.py               the translator: XBE + symbols -> <build>/recomp/*.cpp (M13-D1)
tools/recomp/lift/*.py               decoder, CFG, flags, x87 depths, codegen per instruction family
tools/recomp/test_*.py               the translator's unit tests (hand-assembled bytes)
game/include/game/recomp/cpu.h       Cpu, the guest-memory accessors, call_indirect (M13-D2, D3, D7)
game/src/recomp/*.cpp                the runtime helpers: x87 status and rounding, string ops, atomics, dispatch
game/overrides/<area>.inc            the decompiled rows as X-macro lists (M13-D9)
game/hybrid/src/recomp_rows.cpp      recompiled rows and their entry stubs on the hybrid host (M13-D11)
<build>/recomp/                      generated, never committed: functions, dispatch table, manifest
```

## 3. M14-M16 in outline

- **M14, the portable runtime:**
  - `xkrnl`, `xd3d8`, `xdsound` and `xapi` keep host pointers inside, and take and store guest addresses at their edges through `xmem`. The Xbox structures' pointer fields become `xmem::GuestPtr`/`GuestAddr` (32-bit on every host).
  - Threads are host threads that each run a recompiled start routine on their own `Cpu`. The run token, the virtual clock and the arena of spec M4b carry over.
  - On a 32-bit host the guest arena moves below the image's end plus 96 MB, so that guest memory is one block (the Xbox had 64 MB).
  - `jsrf-native` loads the XBE's data sections and starts at the entry point's translation.
  - Verification: the native host's per-frame hashes of guest memory equal the hybrid host's in deterministic mode.
- **M15, the Vita platform:**
  - `xplat` on SDL3's Vita port: threads, time, input, audio out.
  - An `rhi` backend on vitaGL, with the combiner program as GLSL compiled once by vitaShaRK and cached.
  - Files from `ux0:data/jsrf/` (the user's own game files).
  - A VPK built in WSL (`vita-elf-create`, `vita-make-fself`, `vita-mksfoex`, `vita-pack-vpk`).
  - Memory: the 96 MB guest block plus the renderer's textures in CDRAM.
- **M16, the Cortex-A9:**
  - The NV2A vertex programs translate to GLSL vertex shaders, so the `xshader` interpreter leaves the CPU.
  - The combiner program is specialised per game shader (the game has 11).
  - `xdsound`'s mixer moves to NEON.
  - The functions a Vita profile shows hot get hand-written overrides in NEON-friendly C++. Where the original's bits are not needed they are float, not double, and each is checked against the original by A/B within a stated tolerance on the hybrid host.

## 4. Census (2026-10-07, capstone 5, every function in `functions.csv` and `discovered_functions.csv`)

| Origin | Bytes | Instructions | Mnemonics | x87 | SSE | Indirect call / jmp | `fs:` | `lock` |
|---|---|---|---|---|---|---|---|---|
| game | 1,371,963 | 407,610 | 143 | 23,382 | 2,617 | 4,425 / 614 | 2,129 | 86 |
| xdk | 152,637 | 49,878 | 123 | 3,890 | 92 (and 48 MMX) | 654 / 23 | 17 | — |
| crt | 26,779 | 9,782 | 90 | 138 | — | 37 / 21 | 27 | — |

Instructions that need care in game code:
- `rdtsc` (1);
- `int3` (6);
- `stmxcsr`;
- the transcendentals (`fsin`, `fcos`, `fsincos`, `fpatan`, `f2xm1`, `fyl2x`, `fscale`, `frndint`);
- `cmovcc`;
- `fcmovcc`;
- `les`;
- string ops with `rep` (486 `rep movsd`, 470 `rep stosd`).

XDK code adds `emms` and MMX, `cmpxchg`, `sfence`, `in`/`out`, `wbinvd` and `int` (in code the game never runs). Every game function decodes to its end.

## 5. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | A translation bug corrupts the game far from its cause. | Per-function A/B against the original with an exact write-log footprint (M13-D11). Bisection over `--recompiled` sets with the hash compare (`tools/bisect_replacements.py`). |
| R2 | x87 depth analysis fails on some functions. | The dynamic-stack fallback is exact. The tool lists such functions, which become override candidates. |
| R3 | The generated code is too large or slow to compile for the Vita. | One file per 64 KB of code, built in parallel. `-O2` for game code; `-Os` for code a profile shows cold, if size matters. |
| R4 | Recompiled code is too slow on the Cortex-A9. | M16 overrides by profile. Registers live in host registers (M13-D2), and the x87 in VFP registers (M13-D5). The GPU takes the vertex work. |
| R5 | A caller reads a register its callee left that no convention defines (a hand-written original). | Recompiled-to-recompiled calls keep every register in `Cpu`, so nothing is lost. Only overrides (M13-D9) can differ, and the keeper already covers EAX, ECX and EDX. |
