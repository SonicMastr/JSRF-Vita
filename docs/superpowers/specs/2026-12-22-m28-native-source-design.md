# M28: the game from source (the Jet2 decompilation as the base)

Date: 2026-12-22. Status: in progress. Since the correction of section 6 the base is the Jet2 port itself: it runs
the title on the devkit with the libgxm renderer, 30 to 42 frames a second (2026-12-23). Sections 2 to 4 describe the
first route (Jet2Decomp under the repository's own platform libraries), which section 6 replaces where they differ.

The user's direction of 2026-12-22: "Use this as a base/source for the new progress
https://github.com/2Jet2Set/Jet2". This spec replaces the static translation of the XBE (M13) as the PS Vita's game
code. The translation and the hybrid host stay in the tree until the source build runs the title and the garage.

## 1. What changed

- **Jet2Decomp** (github.com/2Jet2Set/Jet2Decomp, CC0) is a decompilation of the USA XBE that compiles back to the
  retail image byte for byte: the game, the MUSASHI engine, CRI's ADX library and the XDK libraries, in C and C++
  for the XDK 4361's compiler. Its 7,734 functions carry their XBE address as a `// Address:` comment.
- **Jet2** (github.com/2Jet2Set/Jet2) is a PC, Mac, Linux and Android port built on it. It has no licence.

Until now the Vita ran every game function as translated x86 (registers, flags and a guest stack kept in memory),
with decompiled functions laid over it one by one. The game thread is the Vita's CPU bottleneck (specs M19 to
M27). Compiled from source, the same functions are ordinary ARM code.

## 2. Decisions

**M28-D1. The base is Jet2Decomp; Jet2 is reference only.** Jet2Decomp is CC0, so the port builds on it. Jet2 is
unlicensed: nothing from its `host/`, `x64/`, `src/` or tools is copied. Its `src/` overlay is its 480 Hz, online
and mod work, which the Vita does not want: the Vita builds the original 60 Hz game.

**M28-D2. Nothing of the decompilation or the XDK is committed.** Jet2Decomp holds the game's data tables, and the
XDK's headers are Microsoft's (AGENTS rule 3). Both are the user's own copies, named to the build by `JET2DECOMP`
and `XDK_INCLUDE`. The build copies them into the build folder and patches the copies. The pin is Jet2Decomp
`96976d8`; a patch that no longer fits stops the build.

**M28-D3. clang compiles the game; VitaSDK links it.** The source is written in Microsoft's dialect, which clang
takes (`-fms-extensions -fdeclspec -mms-bitfields`) and VitaSDK's GCC does not. clang targets
`armv7a-none-eabi`, Cortex-A9, NEON, hard float, with VitaSDK's headers; its objects link with VitaSDK's `ld`
(checked). `wchar_t` is 16 bits and enums are `int`, as on the Xbox; the platform libraries are built by GCC, so
nothing with a `wchar_t` or an enum crosses between the two but through fixed-width types.

**M28-D4. The Xbox layout is kept, and checked.** The Vita is ILP32 like the Xbox, so structures, files read in
place and offsets hold as written. The decompilation's layout checks (`typedef char check[... ? 1 : -1]`) stay on.
Seven are off, all after a `std::vector` member in `CSoundBuffer` and `CStreamSound` (the 2002 library's vector is
16 bytes, libstdc++'s 12); only the game's own code reads those classes.

**M28-D5. The x86 link scaffolding is left out.** The `fold_*` and `unwind_*` units and the fold headers only steer
the 2002 linker and its exception tables. Their macros are empty here and the units are not compiled.

**M28-D6. Hand-written x86 becomes C++, tested against the assembly itself.** 154 functions are x86 assembly: 118
in 12 units as inline assembly, 36 in `MatrixStack.asm` and `MatrixQuaternions.asm`. Each unit's functions are
written in C++ in `jet2/vita/engine/<Unit>.cpp`, with the decompilation's names and signatures, keeping the
assembly's order of operations; packed SSE has a NEON form beside it. (First plan: reuse `game/src`'s C++ of 100 of
them. Not done: that code takes guest addresses and the split worker's stores, and the assembly itself is the
better reference.) The proof is `jet2/tests/asm_diff`: `run.sh <Unit>` builds the original unit, assembly and all,
and the C++ for 32-bit x86 Linux with clang and compares what they write, bit for bit, over thousands of random
inputs; `run_masm.sh` does the same for the two MASM files through `masm_to_gas.py`. Known limits, kept on
purpose or by nature: which NaN's bits survive when two different NaNs meet; `ACos`/`ASin`/`ATan` use `atan2` for
FPATAN and `FloatPow` uses `pow` (one unit in the last place); `FRandom`, `vDot` and `sub_scale_add` returned an
unrounded x87 value and now return the float; a loop the assembly runs 2^32 times for a count of 0 does the same;
`rdtsc` is a monotonic clock; NEON on the Cortex-A9 flushes denormals. The NEON forms are compiled here and run
first on the device. These functions are the engine's inner loops, so they are also where the Cortex-A9 work goes
(D10).

**M28-D7. The platform side is the repository's own, under the decompiled XAPI.** `xd3d8` with the GXM renderer
and the shader bank, `xdsound`, `xapi` (input), `xkrnl` and `xplat` stay. The game's Win32 calls (threads, events,
files, the heap, time) are served by the decompilation's own `src/XDK/Xapi` units, compiled with the game, and
those call the kernel: `xkrnl`'s exports under their C names. (As first written this decision had no kernel under
XAPI and Win32 written by hand on `xplat`; the decompiled XAPI compiled whole, and `xkrnl` already was its
kernel.) The decompilation's `XDK/XGraphics` and `XDK/Uuid` are compiled too. Direct3D and DirectSound are not:
the game's calls of them, and XAPI's of the kernel, are undefined C names of the game's objects, and
`jet2/vita/platform_aliases.py` makes each a second name of the library function of that name (`NtClose` of
`xkrnl::NtClose`). What no library has is in `jet2/vita/platform/`:
- the Direct3D and DirectSound functions that ran as original code under the translation (pure CPU code, written
  after the decompilation), and Direct3D's globals and default tables as storage (D8);
- the kernel's data exports as the pointers XAPI reads them through, bound to the kernel's storage at start;
- the kernel functions `xkrnl` lacks: the pure ones written out, the rest stops that log their name and end the
  run (`jet2_unimplemented`); no game call was found that reaches one, a failed heap aside;
- Microsoft's C library names, and the wide-string functions with a 16-bit `wchar_t`, which the prelude renames
  `jet2_*` in every game unit because the C library's own are 32-bit and SDL calls those.

The program's start is `jet2/vita/host/`: the kernel on an arena the host reserves (the Vita has no memory below
2 GB, so `xkrnl` accepts arena addresses above it), a copy of the user's XBE header for XAPI
(`jet2_xbe_header`, in place of address `0x10000`), the libraries' services, the renderer and the render loop, and
the kernel's entry thread calling XAPI's `mainXapiStartup`. The game's `main` is renamed `jet2_game_main`, and its
C++ constructors run from `_cinit` on the game's thread, after `XapiInitProcess`, as on the Xbox: some call the
kernel. `scripts/jet2_vita_link.sh` links and packs the VPK (`JSRF00004`).

**M28-D8. Two kinds of address.** A pointer the game stores is a native pointer, so `xmem`'s base is 0 and a
`GuestPtr` is read as it is; a `GuestPtr` is one 32-bit value, which the ARM calling convention passes as it
passes a pointer, so the game's C names (`D3DDevice_Clear`) are bound to the libraries' functions by linker
aliases, with no code between. A constant XBE address in a library is another thing. A census of the libraries'
code found three: Direct3D's globals (`0x0019DCE0`-`0x0019E340`), its default tables (`0x0019A170`-`0x0019A724`)
and XAPI's two device-type objects. All are the XDK libraries' own data, which this build does not compile, so the
platform defines those blocks as arrays, the game's names for parts of them (`D3D__RenderState`,
`D3D__TextureState`, `D3D__DirtyFlags`, `D3D__IndexData`) are aliases into the block, and the libraries reach a
constant address through one function that maps it into its block. (First plan: link the game's data in the XBE's
order. Not needed: no library names a game-owned address.)

**M28-D9. What proves it.** A source build is not bit-exact with the XBE's floats (x87 at 53 bits against VFP
singles), and its memory is not the XBE's, so the hash log (M4b) and A/B (M7) do not carry over. What does: the
title path, the render dHashes within the tolerance the GPU tests use, the audio envelope, the save round trip,
and the input scripts reaching the same screens. The PC keeps a way to run the same source (a 32-bit clang build
for Windows or Linux) so a failure can be found without the device.

**M28-D10. Cortex-A9 hot paths.** Once the source build runs on the device, the Razor profile decides the order
(memory: always profile). The engine's inner loops of D6 are written for the A9 from the start: NEON through
`Float4`, no denormal traps, loads kept inside the 32-byte cache line where the data allows.

## 3. Order of work

1. The game compiles (done but for the 14 assembly units: 462 of 476).
2. The 14 units: the repository's C++ bound to the source's names, the 55 new functions.
3. The data placement (D8) and `xmem::xbe()`.
4. The link: the undefined symbols bound to `xd3d8`, `xdsound`, `xapi`, `xplat`.
5. A PC run of the same source to the title; then the VPK and the device.
6. Profile, and the hot paths.
7. README, AGENTS ("What this project is", the build), the whole-branch review.

## 4. Building

```
JET2DECOMP=/path/to/Jet2Decomp XDK_INCLUDE=/path/to/xdk/include bash scripts/jet2_vita_build.sh
```

in WSL, with VitaSDK and clang 18. It writes `build/jet2-vita/libjet2game.a` and lists the units that fail.
`jet2/vita/prelude.h` is included ahead of every unit; `jet2/vita/patch_xdk.py` and `patch_source.py` hold every
change made to the copies, each with its reason.

## 6. The Jet2 port as the base (since 2026-12-22)

The user corrected the direction on the day this spec was written: "Sorry, not jet2decomp. Just jet2 and how it
handles everything + custom renderer", with "Why are we not targeting 60fps????" and "Make sure this is optimized for
4 cores". These decisions replace D1 and D7 and the build of section 4. D2 to D6 and D8 to D10 hold as written.

**M28-D11. The base is the Jet2 port, whole.** The Vita build compiles the user's clone of Jet2 (pinned at
`837fa76`, with its Jet2Decomp submodule): the game as Jet2's own build prepares it (Jet2Decomp's source with Jet2's
`src/` overlay, patched for a 32-bit target, `jet2/port/build/shadow.py` and `edits.py`), and Jet2's host layer
(`host/`: the Direct3D device over `host/gpu.h`, the sound, the input, the files and the rest of its replacements
for the Xbox libraries; `build/units.py` lists the host files that are left out, each with its reason). The repository's `xd3d8`, `rhi`,
`xkrnl`, `xapi` and `xdsound` and the static recompiler are no longer on the Vita's route. They remain the hybrid
host's, and the place to look first for how a costly subsystem was solved before.

**M28-D12. Nothing of Jet2 is committed.** Jet2 has no licence file. The repository holds only: new files of ours
(`jet2/port/`); the build (`jet2/port/build/`, started by `scripts/jet2_port_build.sh`), which compiles the clone
into a folder outside both trees; and anchored edits. An edit is a short anchor of Jet2's text, its replacement, the
number of times the anchor must occur and a reason, in a list beside the code it serves (`PATCH_LISTS` in
`build/config.py`), applied to a copy in the build folder. An anchor that no longer occurs as often as stated stops
the build. The clone is never modified, and no copy of a Jet2 file is written inside the repository, also not under
an ignored folder.

**M28-D13. Under Jet2's host lies a platform layer of ours** (`jet2/port/platform`): the Win32 and C runtime calls
Jet2's host and the game make (threads, events, critical sections, waits, files, virtual memory, the clock), written
over the Vita's kernel, with a PC build for tests. Every thread has a role, and one table gives each role its core
and priority (`platform/src/placement.cpp`).

**M28-D14. Four cores.** The build is tuned for four cores (the fourth needs CapUnlocker). With three it must start
and run correctly through a checked fallback; its speed there is not a goal.

**M28-D15. The renderer is a libgxm implementation of Jet2's `gpu::Device`** (`jet2/port/gxm`). The device layer's
draws are recorded into a ring and played by a render thread. Shader programs come from a bank built offline with
`psp2cgc` from the keys the game uses; nothing is compiled on the device. `--renderer null` is a device that draws
nothing, for runs that measure the game alone. Every libgxm and kernel fact is taken from the SDK reference and
cited where it is used.

**M28-D16. The target is 60 frames a second in the title flyover**, the heaviest window: the game's thread, the
device layer and the render thread each under 16 ms, and the GPU's frame under 16 ms. The performance work is
specs and plans M29 (the audits and their fixes) and M30 (the device layer on its own thread).

**M28-D17. What proves a change.** The picture is what Jet2 draws. A change that is meant to leave the picture alone
is proven by the frame digest (spec M30, D10 and plan M30a): two builds run with `JET2_EVERY_TICK=1` and the same
`JET2_DIGEST` window must log the same hash for the same tick. The title's content goes by the game's tick, not by
time, so runs are compared by tick and never by second. Timing decisions come from Razor captures (CPU with symbols,
and GPU), not from the log's own numbers.

### Building (replaces section 4)

```
JET2=/path/to/Jet2 [XDK_INCLUDE=/path/to/xdk/include] bash scripts/jet2_port_build.sh
```

in WSL, with VitaSDK, clang 18 and LLVM 18's libLTO. Everything is written to `JET2_PORT_BUILD` (default
`$HOME/.cache/jet2-port`): `eboot.bin`, `link/jet2.elf`, `compile-failures.txt`, `undefined.txt`. The script's head
lists its variables.
