# JSRF Decompilation

A native Windows port of *Jet Set Radio Future* (Xbox, NTSC-U), built incrementally:

1. A 32-bit Windows host (`jsrf.exe`) loads the original `default.xbe` at its original addresses and runs the original x86 code natively.
2. Xbox kernel and XDK library calls are redirected to our own reimplementations.
3. Game functions are replaced, one at a time, with readable C++ that is verified against the original.

**Status: milestone M11.** The host runs the game from its original startup code through the boot logos and the anti-graffiti warning to the title screen, and with a controller on into the game, in a 640×480 window, on our own Xbox kernel, Direct3D 8 (`xd3d8`) and DirectSound (`xdsound`) replacements, and the game's draws are real: the four logo screens, the warning and the title screen (the attract demo of the city and the characters under the 3D title logo) appear in the window, drawn through SDL's GPU API on Direct3D 12. Fixed-function vertex processing runs on the GPU; the game's NV2A vertex programs run in a CPU interpreter (`xshader`), spread over a pool of worker threads (up to 4, one fewer than the machine's logical CPUs). The game's pixel shaders run as emulated NV2A register combiners (spec M5): one GPU program interprets each shader's combiner stages from uniforms, checked against a CPU reference (`xshader::combiner`), so the characters show their banded cel shading and black outlines; four texture stages and four texture-coordinate sets are drawn. The game uses no fog or point sprites up to the first gameplay, so neither is drawn. A frame in which the game does not clear the colour buffer keeps the previous image (the first frame starts black). The game sees Xbox controllers: SDL gamepads and the keyboard, or an input script, and what it reads can be recorded and played back (see Input). The keyboard path (Enter and Z, from the logos into the GG's Garage) is verified by injected key presses; a human visual look and a gamepad check are still pending (`docs/superpowers/notes/2026-10-05-m4a-hand-check.md`). A run can be made deterministic (`--deterministic`, see Lockstep): one guest thread runs at a time on a virtual clock, guest and host code run on separate stacks in a fixed memory arena, and every presented frame can be hashed, so two runs of the same input, and a recording and its replay, write identical hash logs (checked to frame 4000 on the debug and release builds). The game's music and sound effects are mixed and heard (spec M6): `xdsound` mixes every playing DirectSound buffer, including 16-bit PCM, 8-bit PCM and Xbox ADPCM, with its volume, pitch, loops and the 3D distance and stereo position of 3D sounds, into 48 kHz stereo for the default playback device. With `--audio-dump` it also writes that audio to a WAV file. Reverb, voice filters and envelopes are not rendered, and a person has not yet listened to a live run. Decompiled game functions now replace their originals one at a time (spec M7, see Replacing game functions): the first are the game's random-number generator (`rng_seed`, `rng_next15`, `rng_next_unit`). Each replacement is checked two ways: A/B mode runs the original and the replacement on the same state and compares what they did, and a bisection over hash logs finds a replacement that makes a run diverge. The game can be played from New Game into the garage, and it saves and loads through its own screens: a save written by one run loads in another (spec M8, `integration_save`). Render-to-texture works: the game draws into off-screen surfaces and samples them (the character select's portrait). A stall in normal mode (15 s with no frame) writes a minidump. Playing the game through to the end is a person's check that has not been done yet (`docs/superpowers/notes/2026-10-06-m8-hand-check.md`). The decompiled code is portable C++ (spec M9): it replaces the original on this host, where A/B mode and lockstep check it bit for bit, and the same source builds natively for x86-64 and ARM with no static recompilation or translation layer. Packed-float code maps onto SSE and NEON through one small type (`Float4`). The first whole subsystems decompiled that way are the game's hand-written SSE matrix stack (MMATRIX, all 41 of its functions) and its math library (vectors, scalars, binary angles and geometry tests, spec M10). Their hardware-specific steps (reciprocal estimates, the x87's FPATAN and FSINCOS, conversions to integers) go through small seams that are exact on this host and portable everywhere else. The memory allocator every allocation of the game goes through is decompiled too (spec M11): the heap the XBE carries (XAPILIB's copy of NT's), the CRT's `malloc` family and XAPI's `VirtualAlloc`. They reach the kernel through a small table of kernel services, and they are checked by comparing the whole heap, byte for byte, every frame. `python tools/decomp_progress.py` reports how much of the game's code is decompiled. The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones), the [M2 spec](docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md), the [M3a spec](docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md), the [M3b spec](docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md) , the [M4a spec](docs/superpowers/specs/2026-10-05-m4a-input-design.md), the [M4b spec](docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md) and the [M5 spec](docs/superpowers/specs/2026-10-05-m5-shaders-design.md), the [M6 spec](docs/superpowers/specs/2026-10-05-m6-audio-design.md), the [M7 spec](docs/superpowers/specs/2026-10-05-m7-diff-test-design.md), the [M8 spec](docs/superpowers/specs/2026-10-06-m8-playable-design.md), the [M9 spec](docs/superpowers/specs/2026-10-06-m9-portable-game-code-design.md), the [M10 spec](docs/superpowers/specs/2026-10-06-m10-math-library-design.md) and the [M11 spec](docs/superpowers/specs/2026-10-06-m11-heap-design.md).

You need your own copy of the game. No game data is included in, or ever committed to, this repository.

## Requirements

- Windows 10/11, 64-bit. The host itself is a 32-bit program.
- One of:
  - **Visual Studio 2022** with the *Desktop development with C++* workload (includes MSVC, MASM and CMake);
  - **Visual Studio 2026 Build Tools** with the C++ build tools.
- **The Windows SDK**, which both Visual Studio options above include. Its `fxc.exe` compiles the renderer's HLSL programs at build time; build from the developer shell (`scripts/build.ps1` enters it) so CMake can find it.
- **A GPU with Direct3D 12 support** (the host draws through SDL's GPU API on Direct3D 12, with shaders compiled to DXBC at build time; without it the host refuses to start, exit code 1, and the log says `rhi: ...`).
- **CMake 3.28+** and **Ninja**. Both come with Visual Studio; standalone installs work too.
- **Python 3**. It runs `tools/validate_symbols.py` as part of the tests.
- **Git**. The repo uses submodules (doctest and SDL3), so clone with `--recurse-submodules`, or run `git submodule update --init` after cloning.
- *Only to re-export symbols:* Ghidra 12 with the GhidraMCP plugin. Normal building doesn't need it, because the exported symbols are committed in `symbols/`.

## Getting the game files

The host needs the game's extracted disc contents: `default.xbe`, with the `Media` folder next to it. Extract them from your own disc image with any Xbox ISO extraction tool (for example `extract-xiso`). You end up with:

```
<somewhere>\JSRF\
  default.xbe
  Media\
```

The supported version is the NTSC-U release: certificate title ID `0x5345000A`, version 1. `jsrf.exe` refuses any other XBE.

## Building

```powershell
git clone --recurse-submodules https://github.com/SonicMastr/jsrf-decompilation.git
cd jsrf-decompilation
.\scripts\build.ps1 -Preset win-x86-debug
```

`scripts/build.ps1` enters the Visual Studio developer environment for the right architecture, then configures, builds and runs the tests. Options:

| Option | Meaning |
|---|---|
| `-Preset <name>` | Which preset to use (see below). Default `win-x86-debug`. |
| `-NoTest` | Build only; don't run the tests. |
| `-Xbe <path to default.xbe>` | Also run the tests that need the real game (XBE parser facts, the boot-to-title test, refusal tests). Without it they skip. |

| Preset | Builds |
|---|---|
| `win-x86-debug` | the host (`jsrf.exe`), the libraries and all tests |
| `win-x86-release` | the same, optimized (RelWithDebInfo) |
| `win-x64-debug` | the platform-agnostic libraries and their tests only (the host is 32-bit) |

Build output goes to `build/<preset>/`. The host is `build\win-x86-debug\host\jsrf.exe`. The build copies the `symbols/` folder next to it.

Run each preset in a fresh PowerShell window or process. The developer environment accumulates within one session, so building two presets in a row in the same window can fail.

To work in an IDE (Visual Studio 2022 or CLion), open the repository folder directly; no `.sln` is needed. See [AGENTS.md → Opening in an IDE](AGENTS.md#opening-in-an-ide).

### The portable check (WSL)

The decompiled game code and the libraries it needs must build for any CPU (spec M9). `scripts/portable_check.sh` proves it from WSL (or any Linux) with CMake 3.28+ and Ninja:

```bash
bash scripts/portable_check.sh
```

It builds the portable libraries (`xmem`, `game`, `xshader`, `xgraphics`) and their tests (`-DJSRF_PORTABLE_ONLY=ON`) with warnings as errors and no floating-point contraction, then:

- builds and runs them with GCC and with Clang on Linux x86-64, and with GCC for x86-64-v3 when the CPU has FMA (where a compiler could fuse a multiply and an add, which the build forbids: a test checks it);
- compiles them for ARMv7 with VitaSDK's `arm-vita-eabi-g++` (NEON included) when VitaSDK is installed under `$VITASDK` or `/usr/local/vitasdk`;
- builds them for AArch64 when `aarch64-linux-gnu-g++` is installed, and runs the tests there when `qemu-aarch64` is too (`sudo apt install g++-aarch64-linux-gnu qemu-user`).

It skips a missing toolchain with a line saying so, and ends with `portable check: passed`. Build trees go under `~/.cache/jsrf-portable` (`JSRF_PORTABLE_BUILD` changes it).

## Running

```powershell
.\build\win-x86-debug\host\jsrf.exe --xbe "D:\Games\JSRF\default.xbe"
```

| Option | Meaning | Default |
|---|---|---|
| `--xbe <path>` | The game's `default.xbe` (required) | none |
| `--data <dir>` | Folder with the game's files (`Media` inside it), mapped read-only to the Xbox `D:` drive. It must exist; the host refuses to start otherwise. | the XBE's folder |
| `--userdata <dir>` | Writable Xbox drives, created on first use: `hdd\` is the hard disk's partition 1 (saves), `cache\3` to `cache\5` are the cache partitions, and `partition0.bin` is the whole-disk image where the game keeps its cache-partition table. Delete the folder, or at least `partition0.bin`, to make the game set up (format) its cache partition again. | `userdata\` next to `jsrf.exe` |
| `--log <file>` | Log file. Lines are also printed to the console. | `jsrf.log` next to `jsrf.exe` |
| `--symbols <dir>` | Symbol tables exported from Ghidra | `symbols\` next to `jsrf.exe` |
| `--hidden-window` | Create the 640×480 window hidden (the integration tests use this, so they open nothing on screen) | window shown |
| `--run-for <seconds>` | End the process this many seconds after the game starts (1 to 86400; counted from the start of the game's entry thread, after the window and GPU device exist), with exit code 0 and the log line `run-for elapsed` | run until the guest stops or the window is closed |
| `--probe-frames <n>[,<n>...]` | At each listed frame, read the rendered 640×480 image back and log `probe frame <n>: <p>% differs from clear <rrggbb>, <k> colours, dhash <h>`: the share of pixels whose colour differs from the frame's last clear colour, how many distinct colours the image has, and the image's 64-bit difference hash (a 9×8 grid of mean luminance, one bit per cell brighter than its right neighbour; spec M5-D6), which the golden-frame test compares. Frame numbers count the game's `Swap` calls (the window title counts the frames shown, which can be fewer). The frame queue never drops a listed frame (spec M5-D8), so each probe is exactly the frame asked for. The integration tests use this | no probes |
| `--probe-dir <folder>` | Also save each probed image as `frame_<n>.bmp` in this folder, which must exist. The images show the game's art: keep them out of the repository | images not saved |
| `--input-script <file>` | Play the controllers from an input script instead of live input (see Input below). The file must exist; a line the parser rejects stops the start with exit code 1 and the log line `input script <file>: line <n>: <reason>` | live input |
| `--record <file>` | Write every controller change the game reads to `<file>` in the input-script format, so it can be played back with `--input-script` (see Input below). Its folder must exist, and it must not be the `--input-script` file | no recording |
| `--deterministic` | Deterministic run (spec M4b): a virtual clock, one guest thread at a time, and the CRI glue that would spin replaced. The same XBE, data, warm `Z:` cache and input then run the game identically. Needs the guest arena at 0x10000000 (the log says `arena: 512 MB at 0x10000000`) and the kernel state slot at 0x0F000000 (`kernel state slot: 1024 KB at 0x0F000000`); if either is unavailable the start is refused with exit code 1 and a `lockstep: --deterministic needs ...` line (normal mode does not need them) | off |
| `--unpaced` | With `--deterministic`: virtual time runs as fast as the host computes it (tests); `--run-for` counts virtual seconds | paced to host time |
| `--hash-log <file>` | Write the lockstep header (two `#` lines) and then one line per presented frame, `frame <n> tick <t> game_globals=<hash> game_object=<hash> heap=<hash>`: three 64-bit hashes of the game's state (spec M4b §4.3). Needs `--deterministic` (in normal mode the heap would be read while other guest threads may still free it; exit code 2 otherwise). Its folder must exist, and it must not be the `--hash-compare` file; a log that cannot be created stops the start with exit code 1 | no log |
| `--hash-compare <file>` | Compare every presented frame with that hash log (the reference). The first difference ends the run with exit code `3` and the log line `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]`. A reference whose header differs from this run (XBE, arena, mode, epoch, `Z:` cache state or `jsrf.exe` build) is refused at start with exit code 1, naming the field. A reference ended mid-line by `--run-for` is read up to its last whole line, and frames past its end are not compared (`lockstep: reference ends at frame <n>; later frames are not compared`). Needs `--deterministic` (exit code 2 otherwise). The file must exist | no comparison |
| `--mute` | Open no audio device. The mixer still runs (spec M6-D2), so `--audio-dump` still works and a muted run behaves exactly like one with sound. The integration tests use it | sound on the default playback device |
| `--audio-dump <file.wav>` | Write everything the mixer renders to a 48 kHz stereo 16-bit WAV file, whose folder must exist. The file is rewritten once a second, so it is valid up to the last second even if the process dies. It holds the game's sound: keep it out of the repository | no dump |
| `--replacements <file>\|none` | Which decompiled game functions replace their originals (spec M7-D6; see Replacing game functions). `none` replaces none (a pristine run). The file must exist (exit code 2 otherwise); a line naming no replacement, or two replacements of the same function, stops the start with exit code 1 | every replacement except the planted test one |
| `--stack-scrub` | For comparisons (spec M11-D8): every real game replacement row goes through its A/B entry, a row that is not replaced runs its original there, and after every call the guest stack below the call (4 KB) is zeroed. Decompiled code writes nothing to the guest stack while the original wrote its frames there, and the game reads stack it never wrote, so a reference run and a run with replacements are compared with this on in both (`--replacements none --stack-scrub`, then `--stack-scrub --hash-compare`). A row's original that lets other code run stops the run with exit code 5. The log says `game: stack scrub on <n> rows, <m> of them running their original`. Needs `--deterministic` (exit code 2 otherwise) | off |
| `--ab <name>[,<name>...]` | A/B mode for these replacements (spec M7 criterion 3, M9-D7): on the first call and every nth after it, the original runs first on the same state, and a difference in the result, in the game's globals or in the memory the replacement declares it writes (its footprint) ends the run with exit code 5. Each name must be a replacement that is on, not a method or a function with a pointer or reference parameter unless it declares a footprint, because A/B would not compare its writes, and not a row marked lockstep-only (spec M11-D3: the allocator's, whose kernel reservations a snapshot cannot roll back; the hash compare checks those) (exit code 1 otherwise, naming the reason). Needs `--deterministic` (exit code 2 otherwise) | off |
| `--ab-every <n>` | Compare the first call of each `--ab` function and then every nth (n from 1). Needs `--ab` | 64 |
| `--check-layout` | Only verify that the XBE address range is reserved correctly and that the guest arena and the kernel state slot got their fixed bases `0x10000000` and `0x0F000000` (exit code 1 with `layout check failed: ...` otherwise), then exit | none |

Exit codes:

| Code | Meaning |
|---|---|
| `0` | The guest stopped: it asked to reboot, return to the dashboard or shut down, or every guest thread exited (see below). Also: the window was closed (log line `window closed`), Ctrl+C in the console (SDL turns it into a quit event, so it ends the program the same way), and `--run-for` elapsing (log line `run-for elapsed`). Also `--check-layout` when the layout is fine |
| `1` | Refused to start; the log says why (for example a wrong XBE, a `--data` folder that doesn't exist, symbol data that doesn't match it, an input script with an error (`input script <file>: line <n>: ...`), a recording file, `--hash-log` file or `--audio-dump` file that cannot be created (`audio dump: ...`), a `--hash-compare` reference that is malformed or whose header differs from this run (`--hash-compare <file>: <field>: reference <a>, this run <b>`), a `--replacements` file with an unknown name or two replacements of one function, a game replacement whose original's first bytes differ from its registration (`game replacement <name> at <address>: expected <bytes>, found <bytes>`), an `--ab` name that is not a replacement that is on, no 512 MB below 2 GB to reserve for the guest arena, or no usable GPU: the host needs Direct3D 12, and the log says `rhi: ...`). Also a renderer failure while running (`rhi: ...`) |
| `2` | Bad command line, including a malformed `--probe-frames` list, a `--probe-dir` or `--record` folder that doesn't exist, an `--input-script` file that doesn't exist, or `--record` naming the `--input-script` file, a `--hash-log` folder that doesn't exist, a `--hash-compare` file that doesn't exist, `--hash-log` naming the `--hash-compare` file, an `--audio-dump` folder that doesn't exist, a `--replacements` file that doesn't exist, a malformed `--ab` list or `--ab-every` number, `--ab-every` without `--ab`, or a lockstep option (`--hash-log`, `--hash-compare`, `--poke`, `--dump-frame`/`--dump-dir`, `--ab`) used without `--deterministic` or without what it needs (below) |
| `3` | `--hash-compare` found a difference: `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]` |
| `4` | Deterministic run stopped: the run token was held for 10 s without progress (log line `lockstep: token held by thread <id> for 10 s at EIP <addr> [<symbol>]`), or no guest thread could run (`lockstep: deadlock ...`) |
| `5` | A/B mode found a difference: `A/B: <name> differs from the original at call <n>: <what>`, where `<what>` is the first differing register (`EAX`, `EDX:EAX` or `ST0`, original value then replacement value) or `memory at 0x<address>: original 0x<a>, replacement 0x<b>`. Also `A/B: <name>'s original let other code run at call <n> ...` when the original waited or moved the virtual clock, which A/B cannot isolate, and `stack scrub: <name>'s original let other code run ...` under `--stack-scrub` |
| `6` | A decompiled function reached a path that its survey showed was dead in this binary, or a kernel service it needs is missing (spec M11-D4): `game: unreachable path reached: <what> (spec M11-D4)` |
| `0x7A` (122) | Stopped at a trap: the game called something not implemented yet |

In deterministic mode `--run-for` counts virtual seconds, and the log says `lockstep: deterministic mode, paced` (or `unpaced`).

#### Lockstep: hash logs, the warm cache and developer options

A hash log is the proof that two deterministic runs played the game identically. Each line holds the presented frame's number, the game's own tick counter (`*(*(0x22FCE0)+0x87E0)`, which differs from the frame number) and one hash per region: `game_globals` (the game's `.data`/`.bss` with the CRI, Direct3D and DirectSound globals, `0x1EB760`-`0x27E074`), `game_object` (the 0x8840-byte main-loop object) and `heap` (every committed page of the memory the game allocated with `NtAllocateVirtualMemory`). Words that only count time (the debug object count, the frame-rate and profiling dwords of the game object) are hashed as zero. In deterministic mode every guest thread runs guest code on its own stack in the memory arena and host code on a separate host stack there (spec M4b-D13), so stack addresses are the same in every run and nothing the host leaves on a stack reaches game memory; the kernel's own state also sits at a fixed address, in a slot `main()` reserves at `0x0F000000` (a deterministic run is refused without it). The first header line is `# jsrf-lockstep 2` and the second ends with `host-sha1 <SHA-1 of the jsrf.exe file>`: `--hash-compare` refuses a hash log written by another build, naming `host-sha1`, and a hash log from before this field (`# jsrf-lockstep 1`) is refused too. The hash is computed in the game thread's `Swap`, so a run with `--hash-log` or `--hash-compare` reads about 16 MiB per frame.

Compare runs only when `Z:` is warm. The first run on an empty `--userdata` copies the disc to `Z:` (about 22 s) and the game keeps filling it until the garage, so first take a normal boot (or any run) with that `--userdata` to the garage (at least 60 s with `tests/integration/inputs/new_game.txt`), then copy the folder for each run, since a run also changes `Z:`. A deterministic run on a cache without the copy's last file (`Media/Cache/JSRF_CACHE_COMPLETE.CMP`), or with a half-finished `~` file, logs `lockstep: cold Z: cache, this run is not comparable`, and its hash log says `zcache cold`, so `--hash-compare` refuses to compare it with a warm one. Recordings (`--record`) start with the same two header lines.

Developer options (all need `--deterministic`, like `--hash-log` and `--hash-compare`; they hold or change game memory, so keep their folders outside the repository):

| Option | Meaning |
|---|---|
| `--poke <addr>=<dword>@<frame>` | Just before frame `<frame>` is hashed, write the dword (hex, with `0x`) at the 4-byte-aligned address `<addr>`, which must lie inside the mapped XBE (`0x00011000`-`0x00289000`); log line `lockstep: poked 0x<addr> = 0x<value> at frame <n>`. Repeatable. A planted divergence for checking that `--hash-compare` catches one |
| `--poke *<pointer>+<offset>=<dword>@<frame>` | The same, behind a pointer: at that frame, read the dword at `<pointer>` (inside the mapped XBE, 4-byte aligned) and write at that value plus `<offset>` (hex, a multiple of 4), only into the XBE or committed heap memory. For example `*0x0022FCE0+0x7F34=0x80000001@4700` sets game variable 0x1B3 in the main-loop object, which offers saving in the pause map (spec M8-D2). Log line `lockstep: poked 0x<addr> (*0x<pointer>+0x<offset>) = 0x<value> at frame <n>`, or `lockstep: poke ... skipped: ...` when the pointer is 0 or leads outside guest memory |
| `--dump-frame <n> --dump-dir <folder>` | At frame `<n>`, write each hashed region as `<region>.bin` and a `map.txt` (which guest addresses each part of the file holds, and a `stack <id> 0x<low> 0x<high>` line per guest thread's OS stack, for information) into the existing folder; log line `lockstep: frame <n> dumped to <folder>`. Excluded words are written as zero |

To find the dword that made two runs diverge at frame `<n>`: repeat both runs with `--dump-frame <n>` and a different `--dump-dir` each, then run `python tools/lockstep_diff.py <dirA> <dirB>`. It prints `first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>` (exit 1), or `no difference` (exit 0). Its unit tests are the `lockstep_diff` ctest.

#### Replacing game functions

The decompiled game functions live in `game/` (spec M7, M9): portable C++ in `game/src/` (the RNG, the matrix stack in `game/src/matrix/`, the math library in `game/src/math/`, the heap and XAPI's virtual memory in `game/src/xapi/`, the CRT's `malloc` family in `game/src/crt/`), and the x86-only layer that binds them to the original in `game/hybrid/`. Each is a row of `game::replacements()` (`game/hybrid/src/replacements.cpp`) that names the original's address, the C++ function and the original's first bytes; the host checks those bytes and writes a JMP over the original at start. Run `python tools/decomp_progress.py` to see how many of the game's 4,628 functions (and how many bytes of its code) are replaced, in total and per XBE section; library functions the game calls (origin `xdk` or `crt` in `symbols/functions.csv`) count on a line of their own. By default every replacement is on except `planted_rng_next_unit`, a deliberately wrong `rng_next_unit` that exists to test the checks below. A `--replacements` file changes the set, one line each, in order: `name` turns a replacement on, `-name` turns it off, `-*` turns them all off, and blank lines and lines starting with `#` are skipped. For example, to run the planted replacement in place of the real one:

    -rng_next_unit
    planted_rng_next_unit

Two checks catch a wrong replacement, both in deterministic mode:

- **A/B mode** (`--ab rng_next_unit`): on a function's first call and every nth after it (`--ab-every`, 64 by default) the host snapshots the game's globals (`0x1EB760`-`0x27E074`) and the row's footprint, puts the original's bytes back, runs the original on the guest stack, writes the JMP again and restores the snapshot; then the replacement runs, and its result registers and the memory it left must equal the original's. The first difference ends the run with exit code 5. A result is compared by its own bytes (a `bool` by one). A footprint (spec M9-D7, `game::with_footprint`) names the memory outside the globals that a call writes, computed from its arguments, such as the matrix a matrix function writes; a method or a function with a pointer or reference parameter could write anywhere, so `--ab` refuses it unless it declares one. Comparing every call (`--ab-every 1`) makes a run a few times slower. The run ends with `A/B: <n> comparisons (<name> <n>, ...)`.
- **Bisection** (`tools/bisect_replacements.py`): given the hash log of a pristine run (`--replacements none --stack-scrub --hash-log <file>`) and a list of suspect replacements, it reruns the game with halves of the suspects on (`--replacements` and `--hash-compare`) until one is left, and prints `culprit: <name>` (exit 0), `no divergence` or `no single culprit among: <names>` (exit 1); a usage error or a run that ends with another exit code than 0 or 3 exits with 2. Every run must use the same `jsrf.exe` build, start from a copy of the same warm `--userdata` folder (`--snapshot`), and scrub the guest stack as the reference did (`--stack-scrub`; with the heap replaced, an unscrubbed run differs from the reference at frame 2):

      python tools/bisect_replacements.py --reference pristine.hashes --suspects suspects.txt --snapshot warm_userdata -- build\win-x86-debug\host\jsrf.exe --xbe <default.xbe> --hidden-window --mute --deterministic --unpaced --stack-scrub --run-for 60 --input-script tests\integration\inputs\new_game.txt

  Its unit tests are the `bisect_replacements` ctest.

### What a run shows

`jsrf.exe` opens a 640×480 window and runs the render loop on the main thread while the game boots on its own threads. The window title shows how far the game has got: `JSRF - frame <n>`, updated every 60 frames (about once a second). Closing the window or pressing Ctrl+C in the console ends the program with exit code 0 (log line `window closed`). Each of the game's `Swap` calls presents the frame it drew. On the way to the title screen that is: four logo screens, each fading in and out over its own clear colour (black, white, black, dark grey), from about frame 9 to 1459; the anti-graffiti warning, from about frame 1460 to 2422; the 3D title logo flying in; and from about frame 2462 (42 s into the run) the title screen. Frames are drawn by the game's own draw calls: textures are uploaded as the game binds them, and the game's vertex programs run on the CPU. `docs/superpowers/notes/2026-10-02-m3a-window.png` is a capture of M3a's white clear, before anything was drawn.

When the guest stops — it asks to reboot, return to the dashboard or shut down (`HalReturnToFirmware` / `HalInitiateShutdown`), or its last thread exits — `jsrf.exe` logs `guest stopped: <reason>`, flushes the log and exits with 0 straight away (`ExitProcess`), even if other guest threads are still running.

**What you'll see.** The log shows these lines, in this order, except where noted:
- the guest arena, the very first line: `arena: 512 MB at 0x10000000`. Every guest allocation comes from that fixed range, so a run lays memory out the same way every time. If something already occupies it, the log says `arena: fixed base unavailable, lockstep disabled` (a warning) and the game still runs, with the arena at another address. Each time the guest's memory passes another 16 MB, a line `arena: high water <n> MB reserved, <m> MB committed, largest request <k> KB` reports it;
- the XBE being identified;
- the game replacements, before the patch counts line: `game: 136 functions replaced: rng_seed, rng_next15, rng_next_unit, ...` (`game: 0 functions replaced` with `--replacements none`); with `--ab` also `game: A/B on <names>, every <n> calls`, and as the process ends `A/B: <n> comparisons (<name> <n>, ...)`, the count per function; with `--stack-scrub` also `game: stack scrub on <n> rows, <m> of them running their original`;
- the patch counts line:

      patched 24 fs: sites; XDK: 154 registered, 16 trapped, 73 native; kernel: 99 implemented, 21 trapped

  *Registered*: XDK functions replaced by our code. *Trapped*: functions that stop the game with a trap until they are implemented. *Native*: original XAPI functions that run unmodified. *Kernel ... implemented*: kernel functions and variables we provide. The numbers move as the project progresses;
- the GPU device, created before any game code runs:

      rhi: SDL GPU device direct3d12

  The driver name is always `direct3d12`: the renderer's shaders are DXBC, which only SDL's Direct3D 12 driver accepts. If no GPU device can be created the host logs why and exits with 1. With `--probe-frames`, each probed frame adds a `probe frame <n>: ...` line (see the options above). Once the game presents frames, the log also gets `frame <n>: <fps> fps, game QPC drift <x>%` every 600 frames. The drift is measured by calling the game's own `QueryPerformanceCounter` (at the start and end of the interval) and comparing the time it reports with host time: about 0% when our replacement is in place;
- the input source, right after the GPU device: `input: source live` (SDL gamepads and the keyboard), or `input: source script <file>` with `--input-script`; with `--record` also `input: recording to <file>`. If SDL's gamepad subsystem cannot start, live input warns `input: SDL gamepads unavailable (<reason>); keyboard only`. When the game first looks for controllers (about 1 s in, after the device is created) the log gets `input: port 0 connected`, and later `input: port <n> connected` or `disconnected` whenever a controller comes or goes;
- the entry point being called, the game's main thread being created, and the entry thread ending. These lines come from the entry thread. The game's main thread (the next bullet) starts at the same time, so its lines can come before the entry thread's last two;
- XAPI's startup mapping the drives, on the game's main thread. Opens print the Xbox path, the host path and the status (`NtOpenFile` / `NtCreateFile`), and links print the link, its target and the status (`IoCreateSymbolicLink`). It opens the hard disk's partition 1 (`hdd\`), links `D:` (`IoCreateSymbolicLink "\??\D:" -> "\Device\CdRom0"`), creates the title's `TDATA` and `UDATA` folders and their `5345000a` subfolders under `hdd\` and links `T:` and `U:` to the `5345000a` folders. In `UDATA\5345000a` it creates `TitleMeta.xbx`, `TitleImage.xbx` and `SaveImage.xbx`. Then it opens `partition0` and reads the cache-partition table (`NtReadFile "\Device\Harddisk0\Partition0": first read ...`). On a first run with a fresh `--userdata` it formats cache partition 5 (`format \Device\Harddisk0\Partition5: emptied ...`); later runs with the same `--userdata` skip the format. Last it links `Z:` (the utility drive) to that partition. No file under `D:\Media` is read in this stage: the game opens its first one only after `Direct3D_CreateDevice` (below);
- the device being created, by our Direct3D replacement (`xd3d8`), with the game's present parameters (the vblank source starts here: a 59.94 Hz clock whose timer runs the game's vblank callback, and `Swap` waits for it):

      d3d: CreateDevice 640x480, 2 back buffers, interval ONE

- the game's first read from the disc, the font file (`NtCreateFile "\??\D:\Media\Font\TNRoman.bin"`, then `NtReadFile ...: first read of 5632 bytes at offset 0`);
- once the game draws, one line per kind of draw it uses, the first time it uses it. The numbers are the primitive type and the vertex count (for `Begin/End`, the number of vertex-data calls) of that first draw:

      d3d: first DrawIndexedVertices (prim 5, 6)
      d3d: first DrawVertices (prim 6, 4)
      d3d: first Begin/End (prim 6, 10)

  The kinds are `DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `DrawIndexedVerticesUP` and `Begin/End`. These are the lines of a real run (the timings can differ slightly between runs). The first two come within a second of the device being created (about 0.2 s after it in that run), and the `Begin/End` line follows about 42 seconds into the run (42.1 s after the log started in the run recorded in the [trap-loop note](docs/superpowers/notes/2026-10-02-m3a-trap-loop.md));
- every 600 presented frames (about 10 s), the draws of those 600 frames, logged by `xd3d8`'s `Swap`:

      d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)

  For example `d3d: draws 1541 executed, 0 skipped (none)`. A skipped draw is one `xd3d8` cannot render yet. Each reason is listed with its count, only when it is nonzero, and `(none)` stands for no skips. The reasons are `state` (a render-state value with no equivalent), `fvf` (a vertex format it cannot read), `prim` (line loops, quad strips and polygons), `vsh` (a vertex program `xd3d8` cannot run), `decl` (a vertex-shader declaration type it cannot read) and `range` (vertices outside their buffer, which happens when the game reuses memory in a transition frame). Each cause also gets one warning line the first time it happens. During the logos and the warning the line reads `0 skipped (none)`; from the title on, only `range` may appear (spec M3b §4.3), for example `d3d: draws 282942 executed, 0 skipped (none)`;
- with `--probe-frames`, one line per probed frame, from the render thread (see the options above), for example:

      probe frame 3000: 66.1% differs from clear 000000, 25510 colours, dhash 108cf9516458c4f0

  The logos and the warning differ from their clear colour in 3% to 14% of their pixels (text and logos on a plain background), the title in 100%;
- in normal mode, if no frame is presented for 15 s once the first one has been (the game presents frames during its loads, so this means it has stopped), one Error line and a minidump with every thread's stack next to the log, once per stall (spec M8-D4):

      stall: no frame presented for 15 s after frame <n>; minidump <log folder>\jsrf-stall-<process id>-<k>.dmp

  The process keeps running. Holding the window in a move or resize for 15 s also stops frames and counts. Deterministic runs have the run token's watchdog instead (exit code 4);
- a warning whenever one step of the main thread's render loop takes longer than 100 ms: pumping window events, or executing a frame on the GPU backend (which includes waiting for a swapchain image). It names the step, how long it took and the frame (for the event pump, the last frame executed):

      render: execute took 107 ms at frame 2463

  Such a stall makes the game's newer frames push older ones out of the two-frame queue (never a probed one), so it otherwise shows only as a lower `frame <n>` rate. A normal run logs none (the longest step, at the title's first frames, takes about 24 ms);
- the audio output, after the input source: `audio: <device name>, 48000 Hz stereo`, or `audio: muted` with `--mute`, or the warning `audio: no device (<reason>); silent` when there is no playback device (the game then runs silent); with `--audio-dump` also `audio: dump to <file>`. DirectSound is replaced by `xdsound`: buffers have real memory and a play cursor that advances with the kernel's clock, and every 10 ms a mixer reads every playing buffer at its cursor (a stream the game refills, 30 ms ahead of it; spec M6). A sound feature the mixer does not render is named once in a warning (for example `IDirectSoundBuffer_SetLFO: ... LFOs are not rendered`, or an I3DL2 reverb louder than off); the census runs log none;
- the game's first reads of the title screen's files (`Media\Title\LogoE.dat`, `TitleE.dat`, `TitleE.bin`, `playdemo00.dat`), within a second of the device being created. On a first run with a fresh `--userdata` the game also copies its `Media` folder from `D:` to the cache partition `Z:` (many `NtCreateFile` lines for `Z:\Media\...` and their `~` temporary files), which runs from about 1 s to 22 s into the run (roughly 150 file operations a second, between frames) and does not disturb the frame rate. The game then runs at about 59.94 fps with a game QPC drift of 0.00% through the logos and the warning (every 10-second `frame <n>` line reads close to it). The window that contains the title's first frames (`frame 3001`) reads about 59.6 fps (59.58 to 59.69 in five runs on `win-x86-debug`): no frame is dropped there, but the game itself presents a few frames late while it loads the title. The render thread's one-time work at the title's first frame (GPU pipelines, and the upload of 100 textures the game first uses there) now takes 21 to 24 ms a frame over its first two frames; the steady state is 59.94 fps again (`frame 3601`). The integration test allows 59.94 fps ±5%. About 42 seconds in (see the trap-loop note for the measured times), the attract demo's files are loaded (`Player\...`, `Sounds\SE\pv_*.dat`, `Disp\SprNorm1.*`), the title music is opened (`Media\Z_ADX\BGM\title.adx`) and the last of the `d3d: first ...` lines (`Begin/End`, the shadow-darkening quad) appears, and the title screen is drawn. A pacing line looks like:

      frame 1201: 59.94 fps, game QPC drift 0.00%

From here the game keeps running: the process no longer stops at a trap. It runs until you close the window, or until `--run-for` ends it (log line `run-for elapsed`, exit code 0). Anything the game calls that is still unimplemented stops it with a `TRAP` line and exit code `0x7A`:

      TRAP xdk <function> (<address>) called from <caller> [<caller>]

Each trap line names the missing function and where the game called it from. The boot no longer stops at a trap: the integration test (see Tests) checks that the game reaches the title screen and runs 20 seconds past it without one.

If the host crashes instead, the log contains a `CRASH` block with registers and a symbolized stack, and `jsrf-crash.dmp` is written next to the log.

### Input

The game sees Xbox controllers (spec M4a). Without `--input-script` they are live:
- SDL gamepads take ports 0 to 3 in the order they are connected. A gamepad's A/B/X/Y are the Xbox A/B/X/Y, its right and left shoulder buttons are Black and White, its triggers are the analog triggers, and START, BACK, the D-pad, the sticks and the stick clicks map directly. Gamepads are read even while the window is not focused, and the game's rumble reaches a gamepad that has motors.
- The keyboard is port 0 whenever no gamepad is on port 0. Keys reach the game only while the window has focus:

| Key | Xbox controller |
|---|---|
| Arrow keys | D-pad |
| Enter | START |
| Backspace | BACK |
| Z / X / C / V | A / B / X / Y |
| Left Shift / Right Shift | White / Black |
| Q / E | left / right trigger |
| W / A / S / D | left stick up / left / down / right |
| I / J / K / L | right stick up / left / down / right |

At the title, START opens the menu (New Game / Load Game / VS Mode) and START or A picks an entry; in the GG's Garage, A advances the talk text and the left stick moves the player.

**Input scripts** (`--input-script`) are plain text, one change per line; `#` starts a comment and blank lines are ignored:

    # poll port buttons [lt rt [lx ly rx ry]]
    1500 0 START
    1510 0 -
    3000 0 - 0 0 0 32767 0 0

- `poll` counts the game's reads of that port's controller (`XInputGetState`, about one per frame), from 0; the line's state holds from that read until the port's next line. `port` is 0 to 3.
- `buttons` is `-` for none, or names joined by `+`: `UP DOWN LEFT RIGHT START BACK LTHUMB RTHUMB A B X Y BLACK WHITE LT RT` (upper case, each at most once). `A` to `RT` press their analog byte fully (255).
- Optional analog fields: `lt rt` (0 to 255), then `lx ly rx ry` (−32768 to 32767, up is positive). Explicit trigger fields override `LT`/`RT`.
- Every port a script names is plugged in from the start, neutral until its first line. `<poll> <port> disconnect` (poll 1 or later) unplugs it before that read; no line for that port may follow.
- Each port's polls must increase. An error stops the start: `input script <file>: line <n>: <reason>`.

**Recordings** (`--record <file>`) use the same format: the first read of each port, then one line per change, and a `disconnect` line when a controller is unplugged, so a recording plays back with `--input-script`. An unplug is reproduced. What a replay does not reproduce: a script connects every port it names from the start, so a controller that arrived mid-run replays as connected from the start (neutral until its first change), and its poll indices count from boot, so its recorded presses play back early; a controller plugged back in after an unplug is not reconnected (no line may follow a `disconnect`); and a device swap on a port (a gamepad taking port 0 from the keyboard) is not recorded. A script plays back the same button presses at the same reads; the game itself may still differ between runs where it depends on timing (exact replay is milestone M4b). `tests/integration/inputs/new_game.txt` is the script the integration test uses: START presses from the title into New Game, then A presses through the GG's Garage talk. `scripts/live_keys_check.ps1` plays the game with live input by injecting Enter and Z key presses into the window (a keyboard check without a person; it needs an unlocked, otherwise idle desktop).

## Tests

`build.ps1` runs them automatically (`ctest --preset <preset>`):

| Test | What it checks |
|---|---|
| `unit` | doctest unit tests for the libraries and host components: `xplat` (including audio output on SDL's dummy driver, and input: the pad and key map, and a virtual SDL gamepad and pushed key events on a hidden window), `xkrnl`, `xapi` (including the nine XPP input replacements over a fake input source, the Xbox XInput structure layouts and an exact table of the replacements), and `rhi` (frame list validation including the M3b commands and the arena, the frame queue, the null backend's recorded draws and textures, the probe statistics and dHash, the fixed GPU programs, and the SDL GPU backend on a hidden window: clears, draws, stencil masking, mid-frame depth-stencil clears, probe readback and the register-combiner program against the CPU reference within 2/255, skipped on a machine without Direct3D 12), `xmem` (guest addresses), the game core (the RNG, `Float4` against its scalar reference, and the matrix stack, each on guest memory at a non-zero base), `xgraphics` (Morton unswizzle, pixel expansion), `xshader` (the vertex-program decoder, each interpreter opcode and NV2A rule, one whole program end to end, and the register-combiner reference: every input and output mapping, products, dot products, mux, sum, constants, the final combiner, texture modes and two of the game's programs worked by hand), `xd3d8` (the device, Clear/Swap, the vblank source, resources, render targets, the default state, state → pipeline mapping, the pixel key and the combiner configuration, samplers, textures, the vertex path, vertex programs, fixed-function lighting and texture coordinates, the shadow-volume sequence, and an exact table of its replacements) and `xdsound` (buffers, play cursors, worker threads, the Xbox ADPCM decoder, the mixer's read lead, resampling, gains, loops and 3D model, deferred 3D settings, the mix clock and the WAV output, and an exact table of its 50 replacements). The host tests (including the input-script parser and writer, the script, recording and live input sources, and the command line) run only in the x86 presets |
| `validate_symbols` | The committed `symbols/*.csv` match their format and the verified binary facts |
| `lockstep_diff` | The unit tests of `tools/lockstep_diff.py`, the tool that names the first differing dword of two `--dump-frame` folders (python) |
| `bisect_replacements` | The unit tests of `tools/bisect_replacements.py`, with a fake runner and a stand-in for `jsrf.exe` (python) |
| `decomp_progress` | The unit tests of `tools/decomp_progress.py`, on a small table and on the repository's own (python) |
| `layout_check` | `jsrf.exe` really owns VA `0x11000`–`0x288620`, and its guest arena and kernel state slot got the fixed bases `0x10000000` and `0x0F000000` |
| `arena_fixed_base` | A fresh process, with nothing else mapped yet, can reserve the guest arena at its fixed base `0x10000000` (the same call `jsrf.exe` makes first thing in `main()`); it prints `arena: fixed at 0x10000000`, then `kernel state slot: fixed at 0x0F000000` (the slot `main()` reserves right after it, spec M4b-D12) |
| `header_overwrite` | A process linked like `jsrf.exe` turns its own PE header page into the XBE/PE hybrid header (XBE header bytes plus `"MZ"`, `e_lfanew` and a copy of the NT headers) and checks that SEH, minidumps, TLS and module queries still work (spec M2-D3) |
| `integration` | Needs `-Xbe`; takes about 5 minutes. Runs every integration case except the input, lockstep, render, audio, diff and save ones (`--test-case-exclude=input:*,lockstep:*,render:*,audio:*,diff:*,save:*`). Boots the real XBE five times, each with a fresh `--userdata`, `--hidden-window`, `--input-script tests/integration/inputs/none.txt` (an empty script, so a physical gamepad cannot drive the runs), `--run-for 60` and `--probe-frames 190,550,915,1280,1940,2650,2750,2850`, and checks the M3b exit criteria on each run: the ordered `\Media\Title\` opens up to the first `Title*.dat` match `tests/golden/title_path.txt` (the `NtCreateFile` lines for `\??\D:\Media\Title\LogoE.dat` and `TitleE.dat`); XAPI's startup links `D:`, `T:`, `U:` and `Z:`; the GPU device is `direct3d12`; each probe line names exactly its frame; the probe of each logo screen and of the warning (frames 190 to 1940) has at least 2% of its pixels different from that screen's clear colour, and the three title probes (2650, 2750, 2850) at least 30%; the `d3d: draws` lines from the title on report no skipped draws except for reason `range`; no `TRAP` and no `CRASH`, and the process ends by `--run-for` with exit code 0 at least 20 s after the `Title*.dat` open; frame 1000 is presented within 20 s of it; and every `frame <n>` line after it reads 59.94 fps ±5% with a game QPC drift within 1%. Run it on an otherwise idle machine: the first window after the title (`frame 3001`) contains the title's first frames and three probes. In five runs on `win-x86-debug` it read 59.58 to 59.69 fps with no frame dropped, about 2.6 fps above the 56.94 floor. Before the final-review fixes it dropped 12 or 13 frames (3 or 4 to one-time GPU object creation at the title's first frame, 9 to the probes) and read about 58 fps, and a GPU-heavy program running alongside took two runs below the floor. With the process limited to 4 logical CPUs it reads about 56 fps and fails (facts note §10.1.1). A failing run keeps its log in the temp folder and names it. It also checks that the host refuses a corrupted patch table; that it refuses a `--data` folder that doesn't exist (no game files needed); that a crash on a guest thread reaches the crash filter; and that a guest request to return to the firmware ends the process with exit code 0 while another guest thread is still logging (the last two also need no game files) |
| `integration_input` | Needs `-Xbe`; takes about 9 minutes. Run it on an otherwise idle machine: the pacing check (frame 3001 at the title load) fails when another program takes most of the CPU (a 56.52 fps window was seen with a 15-core process running alongside) (`ctest --preset win-x86-debug -R integration_input` runs it alone). Boots the real XBE five times with `--input-script tests/integration/inputs/new_game.txt`, each with a fresh `--userdata`, `--hidden-window` and `--run-for 75`, and checks the M4a exit criterion 1 on each run: `input: source script <file>` and `input: port 0 connected` are logged; the stage marker is in the log (the g_park BGM opens, then `\Partition5\Media\Mission\mssn0101.bin` and `\Partition5\Media\Stage\Stg00_.bin` are read from the cache: the GG's Garage; the plain opens of those files at about 4-5 s happen in every boot and do not count); no `TRAP` and no `CRASH`; the process ends by `--run-for` with exit code 0; and every `frame <n>` line after the `Title*.dat` open reads 59.94 fps ±5% with a game QPC drift within 1%. Then criterion 2: a sixth boot plays the script (plus a second controller that is connected from the start and unplugged at poll 2000, which runs the game's hot-plug path) with `--record`, the log must show `input: port 1 disconnected`, the recording must hold the `disconnect` line and its changes must equal the script's (same poll, port and state for every change), and a seventh boot plays the recording back and must pass the same stage checks. A failing run keeps its log (and the recording) in the temp folder and names it |
| `integration_lockstep` | Needs `-Xbe`; takes about 10 minutes (11 on `win-x86-release`; ctest timeout 1900 s). Run it on an otherwise idle machine. Makes one warm `--userdata` snapshot (a normal 60 s boot of `new_game.txt`, which must reach the garage), then starts every deterministic run from its own copy of it: three runs of the script (`--deterministic --unpaced --run-for 120 --hash-log`, about 2 minutes each, 7,193 frames) must write identical hash logs on frames 1-4000; a `--record` run and the replay of its recording must both write the first run's hash log; a run compared with the first (`--hash-compare`) with `--poke 0x0022E58C=0x12345678@3000` must stop at frame 3000 in `game_globals` with exit code 3, and `tools/lockstep_diff.py` on the two frame-3000 dumps must name `0x0022E58C`; and a paced deterministic title run (60 s) must keep 59.94 fps +/- 5%. |
| `integration_audio` | Needs `-Xbe`; takes about 1.5 minutes (ctest timeout 400 s). Golden audio (spec M6 §1 criterion 4): a warm `--userdata` snapshot, then one deterministic unpaced run of `new_game.txt` (`--run-for 90 --mute --audio-dump`, the dump in the temp folder, deleted afterwards). The dump must be a 48 kHz stereo 16-bit WAV of 90 s; the title music must be louder than -40 dBFS from 40 s to 60 s (it measures about -17.7); and the RMS of each 500 ms window must be within 1.5 dB of `tests/golden/audio_envelope.txt`, which holds loudness numbers only. The test prints each differing window's measured value, so a mixer change meant to alter the sound can re-baseline the file deliberately. Deterministic runs give bit-identical dumps up to the end of the run (the last fraction of a second depends on when the host stops it) |
| `integration_render` | Needs `-Xbe`; takes about 1.5 minutes (ctest timeout 400 s). The golden frames of spec M5 §1 criterion 5: a warm `--userdata` snapshot (as for `integration_lockstep`), then one deterministic unpaced run of `new_game.txt` (`--run-for 90`) probing the frames listed in `tests/golden/render_hashes.txt` (the title over the attract demo's city, the attract demo, Corn in the GG's Garage and the first gameplay frame outside it). Each probe's dHash must be within a Hamming distance of 6 of its golden value, and no draw may be skipped for a reason other than `range`. The test prints each measured dHash, so a renderer change meant to alter a frame can re-baseline the file deliberately; the file holds hashes only, never an image |
| `integration_diff` | Needs `-Xbe`; takes about 17 minutes on the debug build (ctest timeout 3300 s). Spec M7 §1 criteria 2 and 5, M9 criterion 4, M11-D3 and M11-D8: a warm `--userdata` snapshot, then deterministic unpaced runs of `new_game.txt` from copies of it. The runs that compare hash logs all use `--stack-scrub`. A pristine run (`--replacements none --stack-scrub`) writes the reference hash log; a run with the real replacements (the RNG, the matrix stack, the math library, the heap, the CRT's `malloc` family and XAPI's virtual memory) must match it on every frame, at least 4000 (`--hash-compare`, about 7,190 frames); an A/B run of every real replacement that is not lockstep-only (`--ab <all of them> --ab-every 64`, 60 virtual seconds; the test lists the lockstep-only rows, which the hash compare checks instead) must run to its end with comparisons of each one the run calls, and none of the 29 it never calls (`rng_next15`, ten matrix functions, fifteen of the math library and three of the heap, listed in `game/src/matrix/README.md`, `game/src/math/README.md` and `game/src/xapi/README.md`); a run with `planted_rng_next_unit` in place of `rng_next_unit` and `--ab planted_rng_next_unit` must stop with exit code 5 at call 1; and `tools/bisect_replacements.py` over `rng_seed`, `rng_next15` and `planted_rng_next_unit` (scrubbed runs of 60 virtual seconds) must print `culprit: planted_rng_next_unit` |
| `integration_save` | Needs `-Xbe`; takes about 3 minutes (ctest timeout 700 s). Spec M8 §1 criteria 1 and 2, a save written by one run loads in another: a warm `--userdata` snapshot, then run A plays `tests/integration/inputs/save_game.txt` (`--deterministic --unpaced --run-for 100`) with saving unlocked by `--poke *0x0022FCE0+0x7F34=0x80000001@4700` and saves through the pause map; `U:\99271B32E8BB\JSRFDATA.SAV` (41,088 bytes) and `SaveMeta.xbx` must exist in its userdata. Run B starts from a copy of run A's userdata, plays `load_game.txt` (the title's Load Game) and must open `Media\Mission\mssn0197.bin`, which only a loaded game opens. Run B's character select renders its portrait into a render target and samples it (spec M8 criterion 2): its log must have a `d3d: color target ...` line and a `d3d: draws` line after it, no `d3d: draws` line anywhere in the run may report a skip other than `range`, and there must be no `TextureCache layout` warning (a linear texture bound as magenta) and no `draw_target` warning (a fixed-function stage 2 or 3 sampling a target). Neither run may trap or crash |

## Repository layout

| Path | Contents |
|---|---|
| `host/` | The Windows hybrid host: XBE loader, patching, traps, fake Xbox kernel structures, boot, the input sources (live, script, recording), and the lockstep machinery in `host/lockstep/` (CRI glue, token watchdog, per-frame hashes, hash log, `--poke` and `--dump-frame`) |
| `libs/` | Platform-agnostic libraries: `xmem` (guest memory: the Xbox's 32-bit addresses through one base), `xplat` (platform layer over SDL3, including gamepad and keyboard input), `xkrnl` (the Xbox kernel), `xapi` (XAPI replacements: the XPP input functions over an input source the host chooses, memory-unit stubs, and `QueryPerformanceCounter`, which reports host time in the Xbox's 733.33 MHz units), `rhi` (the render interface: frame lists with textures, clears and self-contained draw records, the frame queue, the null backend and the SDL GPU backend with its fixed HLSL programs, including the register-combiner path, and the frame probe), `xgraphics` (texture swizzling and pixel formats), `xshader` (NV2A shaders: the vertex-program decoder and CPU interpreter, and the register-combiner CPU reference), `xd3d8` (Xbox Direct3D 8 replacements: the device, default state, draw state, textures, the vertex path, Clear/Swap into rhi frames, the 59.94 Hz vblank source), `xdsound` (DirectSound: buffers, play cursors, the effects image, and the mixer: Xbox ADPCM and PCM decoding, resampling, volume, 3D, the 10 ms mix clock and the device and WAV outputs) |
| `game/` | The decompiled game code: portable C++ in `game/src/` and `game/include/` (built for every target), and in `game/hybrid/` the x86-only table (`game::replacements()`), convention bindings, A/B entries and footprints, and `game::orig` |
| `tools/` | The Ghidra export script, the symbol validator, `lockstep_diff.py`, `bisect_replacements.py` and `decomp_progress.py` |
| `cmake/`, `scripts/` | The portable-only build and its cross toolchains; `build.ps1` and `portable_check.sh` |
| `symbols/` | Committed symbol exports from Ghidra, plus hand-written overrides and notes |
| `tests/` | Unit and integration tests |
| `docs/superpowers/` | Specs, plans and notes |

Contributors and AI agents should read [AGENTS.md](AGENTS.md) first. It has the project rules, Ghidra workflow and toolchain details.
