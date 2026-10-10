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
| M15 | The Vita platform | `xplat`, `rhi` (vitaGL), audio and input build for the Vita. A VPK runs the recompiled game from `ux0:` to the title on a Vita (or Vita3K) at its native resolution. (The platform branch's GLES2 backend shows the 640×480 frame 4:3 at 725×544; rendering at 960×544 is still to do, §3.) |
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
| M13-D1 | **The translator is Python over capstone** (`tools/recomp/`, `pip install capstone`; capstone 5). It reads the XBE, `symbols/functions.csv`, `discovered_functions.csv`, `calls.csv`, `xdk.csv` and the override table (M13-D9), and writes C++ files into the build tree (`<build>/recomp/`): the functions in 32 files of about equal size (`--shards`), a dispatch table with the XBE's SHA-1, and a manifest. CMake runs it when `JSRF_XBE` is set; without an XBE there is no recompiled code, and the hybrid host still runs the original. `JSRF_RECOMP_DIR` instead builds a translation written before, for machines without capstone (the WSL compilers, the Vita). | The repository's tools are Python, and capstone's x86 detail (operands, the registers and EFLAGS each instruction reads and writes) is what a translator needs. The census used the same decoder. Generation runs once per XBE and takes seconds. |
| M13-D2 | **A function becomes one C++ function over a CPU context.** `void f_0003CA20(Cpu& c)`:<br>- loads the eight general registers it uses from `c` into locals;<br>- runs its blocks as straight-line C++ with `goto` between labels;<br>- stores the registers back before every call and every exit, and reloads them after a call.<br><br>The compiler then keeps them in host registers. `Cpu` (`game/include/game/recomp/cpu.h`) holds:<br>- EAX-EDI;<br>- the direction flag;<br>- the x87 stack (M13-D5) and its control word;<br>- XMM0-7 as four 32-bit lanes and MXCSR;<br>- the two `fs:` bases (M13-D8);<br>- EFLAGS for a jump into another function with live flags (M13-D4). | Locals give the register allocation the user asked for. Syncing at calls keeps every register a caller might hold across a call, which the game's whole-program optimization relies on (spec M12-D13). |
| M13-D3 | **Guest memory is reached only through `xmem`.** Every load and store is `game::recomp::load32(addr)` and the like, which `memcpy` from `xmem::host(addr)`: little-endian and unaligned, as x86 allows. On the Vita the base is a register, and ARM's register-offset addressing makes each access one instruction.<br><br>The guest stack stays in guest memory: `push` and `pop` are stores and loads at `ESP`. A call pushes the original's own return address (the address after the `CALL`), so a function that reads or rewrites its return address (`__SEH_prolog`, `_alloca_probe`) sees what the original saw. | Faithful by construction: no stack slot changes meaning, so the stale-stack reads of M11-D8 behave as in the original. Promoting stack slots to locals is a later optimization for hot functions, by override. |
| M13-D4 | **Flags are locals the compiler prunes.** Each instruction that sets flags stores the flags it defines into local `bool`s (CF, ZF, SF, OF, PF; AF only where read), computed from its operands and result. Each instruction that reads flags reads the locals. `cmp`/`test` followed by `jcc` folds to a plain comparison after optimization.<br><br>Flags are dead across calls and returns: MSVC's code never reads them there. A jump into another function's entry is the exception: some functions are entered by a jump with flags still live. Liveness is a fixpoint over the call graph; a function entered with live flags loads them from `Cpu::eflags`, which every jump into it stores. An instruction that may leave a flag alone (a shift by CL, `rep cmps`) does not end its liveness. | Simple and exact. The optimizer removes the stores no instruction reads. |
| M13-D5 | **The x87 stack is resolved statically per function.** A dataflow pass gives each x87 instruction its stack depth:<br>- the stack is empty at function entry and at calls (MSVC's x86 ABI);<br>- a call to a function whose returns leave one value adds one;<br>- an indirect call adds one when the code after it pops more than it pushed.<br><br>Then ST(i) are `double` locals, and `fxch` and pops are renames. A function where the depth is not one number on every path keeps a dynamic stack in `Cpu` instead, and the tool reports it.<br><br>Precision: the game runs the x87 at 53 bits (CRT `_controlfp(_PC_53)`, 0x0017DB1E), which `double` reproduces except for x87's wider exponent at overflow and underflow. The control word is kept in `Cpu`; `fldcw` that sets a rounding mode other than nearest is honoured by the helpers for `fistp`, `frndint` and `fist`. `fnstsw` builds C0, C2 and C3 from the last comparison, TOP from the depth, and the sticky flags from `Cpu::x87_status`: PE always (every inexact result sets it and the game never clears it; two `fnclex` are in CRT code), DE when a memory operand was a denormal float or double, UE when a store underflowed; IE, ZE and OE are not tracked, nor UE from the inlined `_ftol`'s store, and an exact denormal double store raises UE. FLDCW keeps the control word as FNSTCW reads it back (bit 6 set, bits 7 and 13-15 clear); the rounding control is honoured by FIST, FISTP and FRNDINT only, and a precision below 53 bits stops the run (the CRT's `floor` and `ceil` set 64 bits around FRNDINT, which gives the same integer). **Deviation:** an x87 register holds a 64-bit significand, and precision control rounds only FADD, FSUB, FMUL, FDIV and FSQRT, but the translation keeps every value as a double: a transcendental's result, a constant (FLDPI ...), FILD of a 64-bit integer above 2^53, FLD of an 80-bit value, and a value crossing the hybrid host's boundary are rounded to 53 bits at once, so the next operation can differ in its last bit; the sequences where the game depends on it are hand-written overrides (M10). A function that takes its arguments on the x87 stack (the CRT's `_ftol`, and the few the manifest lists as reading below their entry depth) keeps a dynamic stack; its exit returns the top value in ST0 and leaves the values below it, which a caller may keep there across the call. A call of the CRT's `_ftol` (0x0017C3E8, MSVC 7's round-then-correct one) is inlined as `crt_ftol`, which also leaves what the CRT's leaves: ECX, and its return address, EBP and aligned frame below the caller's ESP. Transcendentals (`fsin`, `fcos`, `fsincos`, `fpatan`, `fptan`, `f2xm1`, `fyl2x`, `fscale`, `fsqrt`) go through `game::x87` (M10-D2): exact on the hybrid host, portable elsewhere. | x87 is 23,382 of the game's instructions. Static depths put them in VFP registers on the Cortex-A9; a dynamic stack in memory would cost a load, an index and a store per operation. |
| M13-D6 | **SSE works lane by lane.**<br>- An XMM register is four 32-bit lanes; packed single-precision instructions compute each lane as `float` through the arithmetic helpers (M15-D13), preserving SSE operand-NaN priority and negative indefinite for newly invalid results. Native ARM guest threads also initialize gradual underflow and round-to-nearest; ordinary C++ alone was insufficient with the Vita's default FPSCR. NEON for hot functions comes from overrides (M16).<br>- Scalar ones work on lane 0.<br>- MXCSR is `Cpu::mxcsr`: `stmxcsr` stores it as it was at entry or after the last call out, so the flags the translation's own SSE work would set are not in it (a documented deviation; the game stores it once, at `0x0015F0F1`, and never loads it). Of those flags `stmxcsr` reports PE set, which every inexact result sets and nothing clears, as FNSTSW does for the x87 (amended in M14: the hybrid host's own SSE code had set PE in the shared MXCSR, which hid the gap until M14-D10 kept the guest's MXCSR across host functions; A/B compares MXCSR but its PE).<br>- `rcpss`, `rsqrtss`, `rcpps` and `rsqrtps` go through M10-D1's estimates.<br>- `cvttss2si` and `cvtss2si` go through `game/convert.h` (M10-D3).<br>- `minss`/`maxss` keep their operand-order rule.<br>- `movaps` faults on a misaligned address, as the original would. | One abstraction. Ordinary lane arithmetic is verified bit for bit; M10-D1 estimates originally allow backend differences. M15-D12 supplies reference-CPU estimates for exact Vita hash comparison. |
| M13-D7 | **Control flow.**<br>- A direct `call` becomes a C++ call of the target's function.<br>- A `jmp` to another function's entry is a tail call (`return f(c);`).<br>- `jmp [table + reg*4]` is a C++ `switch` over the table's entries that lie in the function, read from guest memory at run time; an unknown target stops the run.<br>- `call reg` and `call [mem]` go through `game::recomp::call_indirect(c, target)`. It looks the guest address up in the dispatch table (every entry point, M13-D1) and stops the run on an address with no entry.<br>- A call or jump into the middle of a function gets a secondary entry: a C++ function translated from that address, sharing nothing with its parent. | Every entry point is known (M12-D2), so an indirect call needs no fallback. Secondary entries keep C++'s structure without computed gotos. |
| M13-D8 | **Calls out of game code.**<br>- A call through the kernel thunk table (`call [0x001C3F60+n*4]`, 120 imports) becomes a call of the kernel import's adapter.<br>- A call to an XDK function with a registered replacement (`xd3d8`, `xdsound`, `xapi`) becomes a call of that replacement's adapter.<br><br>On the hybrid host every call out of a translation goes through one hook. A target that is an enabled recompiled row is called directly in C++, with the original's return address pushed as its `CALL` pushes it. Anything else (the original, a decompiled row, a library replacement, a kernel thunk) is called as x86 code on the guest stack, with every register, XMM0-7, MXCSR, the control word and EFLAGS loaded from `Cpu`, and everything stored back after, ST0 included when the x87 stack holds a result. That call pushes a host return address, and the original's goes back into its slot after the call. On the native host (M14) an adapter reads the arguments from `Cpu` and the guest stack, by the convention and signature in the library's table.<br><br>`fs:` in game code has two bases (`symbols/fs_accesses.csv`). `fs:[0]`, the exception list (class tib, 2,152 sites), is the thread's TIB; on the hybrid host that is the Windows TEB, where the original's SEH frames live. Every other offset (class kpcr: 0x4, 0x20, 0x24, 0x28, 0x58) is the thread's KPCR, the fake one on the hybrid host. Because the TEB's list is shared with the host, translated code and the hooks that run it hold no object with a destructor: on 32-bit Windows MSVC registers an exception record for one, and the translation would read it as the head. | The libraries are already native C++; the recompiled code calls them, and only the adapters differ per host. |
| M13-D9 | **Overrides by address (moved to M14: on the hybrid host the decompiled rows already override, through their own patches, and the translations call them as x86 code).** The decompiled functions' rows (`game/hybrid/src/rows/`) move to a portable form: each area's rows become an X-macro list (`game/overrides/<area>.inc`) of address, function, convention and bytes. The hybrid build expands it into the existing row tables, footprints and lockstep reasons included. The recompiled build expands it into context adapters: `void o_00039BE0(Cpu& c)` reads `this`, the stack arguments and the convention's registers, calls the portable function, and writes EAX, EDX or ST0 and the popped stack. The translator emits calls to `o_` functions instead of translating an overridden address. | One list for both builds. A hot path written by hand replaces its translation everywhere the moment its row exists. |
| M13-D10 | **The generated code builds as one static library per target** (`game_recomp`). It compiles with warnings off (the project's `/W4` replaced by `/W0` on the target, `-w` elsewhere: `jsrf_generated_code` in `game/CMakeLists.txt`), since the translation is mechanical, reads locals it just wrote and leaves labels no jump uses. It builds with `/O2` (`-O2` elsewhere), and with `-fno-strict-aliasing` because guest memory is reached at every type. | Readable output matters less than the readable translator: the generated C++ is never committed and never edited. |
| M13-D11 | **Recompiled rows on the hybrid host** (`game/hybrid/src/recomp_rows.cpp`, `host/patch/recompiled*.cpp`).<br>- Deterministic mode only (`--recompiled` needs `--deterministic`): one guest thread runs at a time, so one `Cpu` serves the process, and a call out stores every register back when it returns.<br>- Each patched row's JMP goes to a 15-byte stub that stores EAX and enters `recomp_enter`. It stores every other register, EFLAGS, XMM0-7, the control word, MXCSR and both `fs:` bases without touching the guest stack, moves to the thread's host stack as the guest-entry stub does (xkrnl publishes `StackSwitchState`), runs the row, and returns to the guest's return address with the registers and ESP the translation left.<br>- No register keeper: the translation leaves every register as the original does, which the keeper's restore of ECX and EDX would undo.<br>- The x87 stack and its sticky flags cross too: the entry moves the FPU's values into `Cpu::st` (arguments of a function that takes them there) and the flags into `Cpu::x87_status`; a call out and the way back give the FPU the context's flags (FNSTENV/FLDENV) and push `Cpu::st` back, the result on top.<br>- `--recompiled` chooses the set: `all`, or names (`f_0003CA20`). An address another patch owns (a decompiled row that is on, a stack-scrub entry) stays with it. Only a function start that code reaches by CALL alone is patched (the translator's `kEntryCallOnly`): x86 code that jumps or falls into an entry (an entry inside a function, or a mis-split start such as `0x0007DAEE`, which `0x0007DAE0` falls into) has no return address at ESP. Those entries run for calls and jumps from translations only, and always, chosen or not. A row whose JMP would cut into other code (another entry within its first 5 bytes, or a short function not followed by padding) is not patched either. The boot refuses a translation of another XBE (its SHA-1).<br>- A/B (`--ab recompiled` or names): a compared call runs the translation with every guest write logged (the old bytes), undoes the writes, runs the original from the same registers with its bytes put back, and compares the registers, XMM0-7, ST0, the dynamic x87 stack, every byte the translation wrote, and the game globals on a function's first comparison and every 64th. A call whose translation called x86 code or read RDTSC keeps its effects and is not compared, and hands its write log to the comparison that encloses it. Only a call is compared, never a jump into a row. Comparisons nest, so a function that never returns does not hold off the rest; none starts while an original runs. A dword where the original holds the host return address its call got and the translation the guest's is the same value (`__SEH_prolog` copies its return address). | The strongest check there is: each translated function runs beside the original on the same state, on real game data. The write log gives every recompiled row an exact footprint, so A/B needs no hand-written ones. |
| M13-D12 | **What is not translated.**<br>- C++ exception unwinding: a `_CxxThrowException` or `RtlRaiseException` stops the run (spec M12-D7).<br>- `int3`, `hlt`, `in`, `out`, `wbinvd`, `cli`/`sti`, `iretd` and the other privileged instructions in XDK code the game never runs: each becomes a stop with its address.<br>- `rdtsc` reads the kernel's virtual clock on `QueryPerformanceCounter`'s scale (M3a §4.6), without moving it: the original's RDTSC never moves the virtual clock, and a read that did would shift every later time the game reads. The game's one RDTSC (0x0015FA20) discards its result. | The census (§4) shows where each one is. None is on a path the scripts reach. |

### 2.3 Layout

```
tools/recomp/recomp.py               the translator's command line: XBE + symbols -> <build>/recomp/*.cpp (M13-D1)
tools/recomp/{image,flow,semantics}.py   the XBE and symbols, the control flow, flag and x87 analyses, flag semantics
tools/recomp/emit*.py                codegen: the function, and the integer, x87 and SSE instruction families
tools/recomp/fixtures.py, test_recomp.py   hand-assembled test programs' loader, and the translator's unit tests
tests/recomp/fixtures.py, generated/       the test programs and their committed translation (not game code)
game/include/game/recomp/            cpu.h (Cpu, guest memory), ops.h (division, x87, _ftol, string ops), runtime.h
game/src/recomp/runtime.cpp          the dispatch table, the hooks, the atomic section, the 80-bit format
game/hybrid/src/recomp_rows.cpp      the context, the entry and the x86 call (assembly), the exact x87 (M13-D11)
host/patch/recompiled.cpp, recompiled_ab.cpp   choosing and patching the rows; their A/B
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
    - Implemented: the OpenGL ES 2.0 backend (`libs/rhi/src/gles2/`), whose GLSL ES 1.00 programs vitaGL translates to Cg and vitaShaRK compiles, and M15's cache for verified vitaGL program binaries under `ux0:data/jsrf/shaders/`. Cache rendering still needs device verification. The game's frame is shown at 640×480 scaled 4:3; rendering at native 960×544 waits for M16. `docs/superpowers/notes/2026-10-07-gles2-vita-notes.md` records the backend's deviations, binary facts and open problems.
  - Files from `ux0:data/jsrf/` (the user's own game files).
  - A VPK built in WSL (`vita-elf-create`, `vita-make-fself`, `vita-mksfoex`, `vita-pack-vpk`).
  - Memory: the guest block (the XBE image and the 128 MB arena, spec M14-D1) plus the renderer's textures in CDRAM.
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
