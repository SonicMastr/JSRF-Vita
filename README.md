# JSRF Decompilation

A native Windows port of *Jet Set Radio Future* (Xbox, NTSC-U), built incrementally:

1. A 32-bit Windows host (`jsrf.exe`) loads the original `default.xbe` at its original addresses and runs the original x86 code natively.
2. Xbox kernel and XDK library calls are redirected to our own reimplementations.
3. Game functions are replaced, one at a time, with readable C++ that is verified against the original.

**Status: milestone M15.** The host runs the game from its original startup code through the boot logos and the anti-graffiti warning to the title screen, and with a controller on into the game, in a 640×480 window, on our own Xbox kernel, Direct3D 8 (`xd3d8`) and DirectSound (`xdsound`) replacements, and the game's draws are real: the four logo screens, the warning and the title screen (the attract demo of the city and the characters under the 3D title logo) appear in the window, drawn through SDL's GPU API on Direct3D 12. Fixed-function vertex processing runs on the GPU; the game's NV2A vertex programs run in a CPU interpreter (`xshader`), spread over a pool of worker threads (up to 4, one fewer than the machine's logical CPUs). The game's pixel shaders run as emulated NV2A register combiners (spec M5): one GPU program interprets each shader's combiner stages from uniforms, checked against a CPU reference (`xshader::combiner`), so the characters show their banded cel shading and black outlines; four texture stages and four texture-coordinate sets are drawn. The game uses no fog or point sprites up to the first gameplay, so neither is drawn. A frame in which the game does not clear the colour buffer keeps the previous image (the first frame starts black). The game sees Xbox controllers: SDL gamepads and the keyboard, or an input script, and what it reads can be recorded and played back (see Input). The keyboard path (Enter and Z, from the logos into the GG's Garage) is verified by injected key presses; a human visual look and a gamepad check are still pending (`docs/superpowers/notes/2026-10-05-m4a-hand-check.md`). A run can be made deterministic (`--deterministic`, see Lockstep): one guest thread runs at a time on a virtual clock, guest and host code run on separate stacks in a fixed memory arena, and every presented frame can be hashed, so two runs of the same input, and a recording and its replay, write identical hash logs (checked to frame 4000 on the debug and release builds). The game's music and sound effects are mixed and heard (spec M6): `xdsound` mixes every playing DirectSound buffer, including 16-bit PCM, 8-bit PCM and Xbox ADPCM, with its volume, pitch, loops and the 3D distance and stereo position of 3D sounds, into 48 kHz stereo for the default playback device. With `--audio-dump` it also writes that audio to a WAV file. Reverb, voice filters and envelopes are not rendered, and a person has not yet listened to a live run. Decompiled game functions now replace their originals one at a time (spec M7, see Replacing game functions): the first are the game's random-number generator (`rng_seed`, `rng_next15`, `rng_next_unit`). Each replacement is checked two ways: A/B mode runs the original and the replacement on the same state and compares what they did, and a bisection over hash logs finds a replacement that makes a run diverge. The game can be played from New Game into the garage, and it saves and loads through its own screens: a save written by one run loads in another (spec M8, `integration_save`). Render-to-texture works: the game draws into off-screen surfaces and samples them (the character select's portrait). A stall in normal mode (15 s with no frame) writes a minidump. Playing the game through to the end is a person's check that has not been done yet (`docs/superpowers/notes/2026-10-06-m8-hand-check.md`). The decompiled code is portable C++ (spec M9): it replaces the original on this host, where A/B mode and lockstep check it bit for bit, and the same source builds natively for x86-64 and ARM with no static recompilation or translation layer. Packed-float code maps onto SSE and NEON through one small type (`Float4`). The first whole subsystems decompiled that way are the game's hand-written SSE matrix stack (MMATRIX, all 41 of its functions) and its math library (vectors, scalars, binary angles and geometry tests, spec M10). Their hardware-specific steps (reciprocal estimates, the x87's FPATAN and FSINCOS, conversions to integers) go through small seams that are exact on this host and portable everywhere else. The memory allocator every allocation of the game goes through is decompiled too (spec M11): the heap the XBE carries (XAPILIB's copy of NT's), the CRT's `malloc` family and XAPI's `VirtualAlloc`. They reach the kernel through a small table of kernel services, and they are checked by comparing the whole heap, byte for byte, every frame. Game code is now decompiled a whole source file at a time (spec M12), in batches that run in parallel: a committed call graph and the functions Ghidra never defined say what can be decompiled next (`python tools/decomp_frontier.py`), and the first file, 0x00038000-0x00040540, is done: the game-progress object (unlocks, collectibles, records and the save), the media loader's handlers, the graffiti-spot registry, the text printer, the stage checkpoints and the light, with the task system every game object derives from. The game was built with whole-program optimization, so a caller may keep a value in a register across a call; the host's entry for every replaced function gives back ECX and EDX, and EAX when the function's result is not in it. `python tools/decomp_progress.py` reports how much of the game's code is decompiled (283 of 6,334 functions). Since M13 the route to other platforms, the PS Vita first, is static recompilation (spec M13): `tools/recomp/` translates every function of your own XBE (7,642: the game's, the CRT's and the XDK's) into portable C++ when you build with `-Xbe`, and the decompiled functions override that translation where they exist. The translation is never committed, since it is the game's code. On this host `--recompiled all` runs it in place of the original (in deterministic mode), and deterministic runs of the three input scripts then match the original's hash logs frame for frame for 120 virtual seconds; `--ab recompiled` compares each translated function with its original on the game's own data. The PS Vita's renderer exists too: an OpenGL ES 2.0 backend whose programs are GLSL ES, which the host can use in place of SDL GPU (`--renderer gles2`, drawing the title like SDL GPU), and a Vita build in WSL (`scripts/vita_build.sh`, see The PS Vita build) that packs a smoke app of the platform layer and that renderer; the smoke and native game packages now run on the connected Vita devkit through TMServer. Console Size testing reaches opening gameplay, with exact PC hash parity; current device speed and coverage are described in The PS Vita build below. The native runtime has begun (spec M14): the guest arena and the kernel's state now sit at fixed addresses inside `jsrf.exe`'s own image (0x02000000 and 0x0A000000), and the kernel, Direct3D, DirectSound and XAPI take and give 32-bit guest addresses through `xmem` instead of host pointers. Every block of memory the game can reach has the same size on every host (the host side of a thread, a file, a shader or a sound buffer lives in host tables), and the libraries' unit tests run with guest memory at a non-zero base, above 4 GB on a 64-bit build, so the same libraries can serve the recompiled game on a 64-bit host and on the Vita. And they do: `jsrf-native` (spec M14, see jsrf-native below) runs the game on Windows x64 and on Linux with no x86 code at all, from the translation of your XBE, the decompiled functions overriding it, the kernel and the libraries reached through adapters, through the logos and the title into the garage. The translator also finds the code Ghidra never disassembled (1,308 functions reached only through pointers, one of them, 0x000FFFD0, under a start Ghidra made from a constant, which the translator demotes). A deterministic `jsrf-native` run writes the hybrid host's `--recompiled all` hash log frame for frame, with the decompiled functions off or on, from MSVC, GCC and Clang builds alike, and the Vita build compiles the native host's core and the translation for the Cortex-A9. The roadmap is in the [architecture spec](docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md) (§11, milestones), the [M2 spec](docs/superpowers/specs/2026-10-01-m2-kernel-xapi-boot-design.md), the [M3a spec](docs/superpowers/specs/2026-10-02-m3a-frames-on-screen-design.md), the [M3b spec](docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md) , the [M4a spec](docs/superpowers/specs/2026-10-05-m4a-input-design.md), the [M4b spec](docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md) and the [M5 spec](docs/superpowers/specs/2026-10-05-m5-shaders-design.md), the [M6 spec](docs/superpowers/specs/2026-10-05-m6-audio-design.md), the [M7 spec](docs/superpowers/specs/2026-10-05-m7-diff-test-design.md), the [M8 spec](docs/superpowers/specs/2026-10-06-m8-playable-design.md), the [M9 spec](docs/superpowers/specs/2026-10-06-m9-portable-game-code-design.md), the [M10 spec](docs/superpowers/specs/2026-10-06-m10-math-library-design.md), the [M11 spec](docs/superpowers/specs/2026-10-06-m11-heap-design.md), the [M12 spec](docs/superpowers/specs/2026-10-06-m12-progress-design.md), the [M13 spec](docs/superpowers/specs/2026-10-07-m13-vita-port-design.md) and the [M14 spec](docs/superpowers/specs/2026-10-07-m14-native-runtime-design.md).

You need your own copy of the game. No game data is included in, or ever committed to, this repository.

The [optimization guide](docs/optimizations.md) records native CPU, shader, memory and threading changes, their reasons, measured results, rejected experiments and current priorities.

## Requirements

- Windows 10/11, 64-bit. The host itself is a 32-bit program.
- One of:
  - **Visual Studio 2022** with the *Desktop development with C++* workload (includes MSVC, MASM and CMake);
  - **Visual Studio 2026 Build Tools** with the C++ build tools.
- **The Windows SDK**, which both Visual Studio options above include. Its `fxc.exe` compiles the renderer's HLSL programs at build time; build from the developer shell (`scripts/build.ps1` enters it) so CMake can find it.
- **A GPU with Direct3D 12 support** (the host draws through SDL's GPU API on Direct3D 12, with shaders compiled to DXBC at build time; without it the host refuses to start, exit code 1, and the log says `rhi: ...`).
- **CMake 3.28+** and **Ninja**. Both come with Visual Studio; standalone installs work too.
- **Python 3** with the `capstone` disassembler module, 5.0 or later (`python -m pip install capstone`). The tests run `tools/validate_symbols.py` and the static recompiler's own tests, and with `-Xbe` the build runs the recompiler, `tools/recomp/recomp.py`, which decodes the XBE with capstone (spec M13).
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
| `win-x64-debug` | the libraries, the host code both hosts share (`host_common/`), the native runtime and their tests; with `-Xbe`, also `jsrf-native.exe` (the native host; `jsrf.exe` is 32-bit only) |

Build output goes to `build/<preset>/`. The host is `build\win-x86-debug\host\jsrf.exe`. The build copies the `symbols/` folder next to it.

Run each preset in a fresh PowerShell window or process. The developer environment accumulates within one session, so building two presets in a row in the same window can fail.

To work in an IDE (Visual Studio 2022 or CLion), open the repository folder directly; no `.sln` is needed. See [AGENTS.md → Opening in an IDE](AGENTS.md#opening-in-an-ide).

### The portable check (WSL)

The decompiled game code and the libraries it needs must build for any CPU (spec M9). `scripts/portable_check.sh` proves it from WSL (or any Linux) with CMake 3.28+ and Ninja:

```bash
bash scripts/portable_check.sh
```

It builds the portable libraries (`xmem`, `game`, `xshader`, `xgraphics`) and their tests (`-DJSRF_PORTABLE_ONLY=ON`) with warnings as errors and no floating-point contraction, then:

- builds and runs them with GCC and with Clang on Linux x86-64, and with GCC for x86-64-v3 when the CPU has FMA (where a compiler could fuse a multiply and an add, which the build forbids: a test checks it), and with GCC and `-DJSRF_FLOAT4_SCALAR`, the scalar `Float4` the Vita's game code uses (the matrix batch's scalar branch runs only there);
- compiles them for ARMv7 with VitaSDK's `arm-vita-eabi-g++` (NEON included) when VitaSDK is installed under `$VITASDK` or `/usr/local/vitasdk`;
- builds them for AArch64 when `aarch64-linux-gnu-g++` is installed, and runs the tests there when `qemu-aarch64` is too (`sudo apt install g++-aarch64-linux-gnu qemu-user`).

It skips a missing toolchain with a line saying so, and ends with `portable check: passed`. Build trees go under `~/.cache/jsrf-portable` (`JSRF_PORTABLE_BUILD` changes it). With `JSRF_RECOMP_DIR` set to a translation of the XBE that a Windows build wrote (its `build/<preset>/recomp` folder, seen from WSL as `/mnt/c/...`), every step also compiles that translation (spec M13 criterion 2); the Python `capstone` module is not needed in WSL for that.

### jsrf-native: the game with no x86 code (Windows x64, Linux)

`jsrf-native` (spec M14-D9) runs the translation of your XBE (spec M13) on a 64-bit host: no instruction of the original runs, the kernel and the libraries are reached through adapters, and every guest thread runs on its own `Cpu` and arena stack. It takes `jsrf.exe`'s command line minus the options that patch or run x86 code (`--check-layout`, `--ab`, `--ab-every`, `--stack-scrub`, `--recompiled`, `--skip-draw-every`, `--tick-hash-log`, `--tick-dump`: exit code 2 with a line naming them). The decompiled game functions override their translations, each after its original's bytes are checked, as `jsrf.exe`'s replacements do: every one by default, those a `--replacements` file names, or none (`--replacements none`); the log's `translation:` line ends with `game: <n> decompiled functions on`. Their rows are the override lists both hosts expand (`game/overrides/<area>.inc`, spec M14-D11). The planted test row (`planted_rng_next_unit`) is `jsrf.exe`'s alone, so a `--replacements` file that names it stops `jsrf-native` with `no replacement named`. A call of code with no translation, an unimplemented kernel function or a trapped XDK function stops it with a `TRAP ...` line and exit code `0x7A`.

On Windows the `win-x64-debug` preset builds it when configured with the XBE: `build\win-x64-debug\host_native\jsrf-native.exe` (`build.ps1 -Preset win-x64-debug -Xbe <default.xbe>`). On Linux, GCC or Clang build it from the translation a Windows build wrote, so the Python `capstone` module is not needed there. In WSL, SDL is built without a display server or Wayland, so run with `--renderer null` and `--mute`:

```bash
cmake -S . -B ~/.cache/jsrf-linux -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSDL_X11=OFF -DSDL_WAYLAND=OFF -DSDL_UNIX_CONSOLE_BUILD=ON -DJSRF_RECOMP_DIR=/mnt/c/<repo>/build/win-x64-debug/recomp
```

```bash
cmake --build ~/.cache/jsrf-linux --target jsrf-native jsrf_tests
```

The unit tests (`~/.cache/jsrf-linux/tests/jsrf_tests`) pass with both compilers; tests that need a window skip with no video device. A deterministic run of `new_game.txt` reaches the garage, and its hash log is the hybrid host's `--recompiled all` log frame for frame, with no decompiled function on either host and with every one on: 3,597 frames over 60 virtual seconds on Windows (MSVC, 18 s on the debug build) and on Linux (GCC and Clang, 37 s), checked by `integration_native` and with `--hash-compare` between them. The Vita build also compiles and packs the native executable for the Cortex-A9 and matches the PC reference on the tested opening route (M15, below).

A native build's translation reaches guest memory directly, from one base held in a register (spec M16-D9): it never calls a write hook. A qualification build that installs `game::recomp::g_write_hook` to observe the translation's writes configures with `-DJSRF_RECOMP_TRACK_WRITES=ON`. The hybrid host's translation always observes writes, as A/B needs. Every backward jump in the translation is a compiler barrier (`JSRF_RC_LOOP_BARRIER`), so a guest loop that polls a flag reads it again each time round. `jsrf_recomp_direct_tests` runs the recompiler's fixtures through the direct accessors (ctest `recomp_direct`).

The translation reads every jump table's row from guest memory as the original does: each row the translator found (bounded by the checks before the jump, or read from the export's marks for the game's state dispatches, which have none) is a case, and a row the game wrote later goes through the dispatch table. Its manifest (`build\win-x64-debug\recomp\recomp_manifest.txt`) ends with a coverage report: every table jump with its rows and how they were bounded, every code address held in `.rdata` and `.data` with what lies there, every call table, every function pointer the code calls through, and every routine handed to `CreateThread`, `_atexit` or the kernel. The generation fails, and with it the build, when a table jump's case, a vtable's or call table's row, a function pointer's value or a registered routine has no translation; the manifest's `missing` lines name each (`docs/superpowers/notes/2026-10-18-recomp-table-coverage.md`).

### The PS Vita build (WSL)

The PS Vita build (spec M13 §3, M15) uses `xplat` on SDL3's Vita port and the GLES2 renderer on vitaGL. It builds the smoke app and, when `JSRF_RECOMP_DIR` names a translation of your XBE, the native game host. The bounded-storage production package completes the opening route on the devkit. Final device parity, desktop suites and branch review pass; the measured speed and remaining coverage are described below. Build from WSL (or Linux):

```bash
bash scripts/vita_build.sh            # Smoke app; Release, or pass Debug
JSRF_RECOMP_DIR="/mnt/c/<repo>/build/win-x64-debug/recomp" bash scripts/vita_build.sh
```

It needs [VitaSDK](https://vitasdk.org) under `$VITASDK` (default `/usr/local/vitasdk`) with its static SDL3 and vitaGL (both come with VitaSDK's packages), CMake 3.28+, Ninja and Python 3. Building the native GXM renderer's program bank (spec M17) also needs `psp2cgc` from the PSP2 SDK (3.5.0 build 13276), on Windows, because the bank is compiled offline from the repository's own Cg emitters and nothing is compiled on the device; the Vita package itself still builds without it. When `glslangValidator` is installed (`sudo apt install glslang-tools`) it first checks the GLES2 programs against GLSL ES 1.00, since the Vita compiles them only at run time: the installed vitaGL takes GLSL through its built-in GLSL-to-Cg translator and compiles the result with vitaShaRK, so the desktop and the Vita run the same program sources (`libs/rhi/src/gles2/shaders/`). It configures `build/vita` with `cmake/toolchains/vita.cmake`, builds the libraries, shared host services and smoke app with warnings as errors, and packs `build/vita/jsrf_smoke.vpk` (title ID `JSRF00001`). With `JSRF_RECOMP_DIR` it also builds your translation and packs `build/vita/jsrf.vpk` (title ID `JSRF00002`) with the committed symbol tables and generated placeholder art. The native VPK contains your translation: keep it local and never commit or distribute it.

A native Vita build also needs an x86 host C++ compiler (`g++`, or `CXX_FOR_BUILD`). The script captures and verifies the host CPU's SSE reciprocal/rsqrt estimates, then builds the Vita code with those tables. Intel and AMD estimates can differ: generate the PC hash reference on this CPU, or set `JSRF_SSE_ESTIMATE_PROFILE` to a header captured on the reference PC with `tools/sse_estimates/capture.cpp`. Generated tables remain in `build/vita/sse_estimates/`. A non-x86 build host needs an existing profile. The profile occupies 24 KiB on the device.

**The production build.** The repository alone builds the measured Vita configuration (spec M16-D13 to D16); no private overlay is needed. Build the vitaGL archive once, outside the repository, then the port with it:

```bash
bash scripts/build_vitagl.sh ~/vitagl-production production
JSRF_VITAGL_LIBRARY=~/vitagl-production/libvitaGL.a JSRF_RECOMP_DIR="/mnt/c/<repo>/build/win-x64-debug/recomp" bash scripts/vita_build.sh
```

- `scripts/build_vitagl.sh <out-dir> production|razor-cpu|razor-gpu` fetches vitaGL at the pinned revision ed51b21 (git and network), applies the two patches in `tools/vitagl/`, builds the profile's flags in a clean environment with deterministic `ar`, and writes `libvitaGL.a` and its sidecar `libvitaGL.a.jsrf` (revision, patch hashes, profile, flags, archive SHA-256). `production` is `NO_DEBUG=1 USE_SCRATCH_MEMORY=1 TEXTURE_UPLOADS_SPEEDHACK=1` and imports no Razor; `razor-cpu` and `razor-gpu` add the profiling flags for the Razor builds below. `<out-dir>` must be outside the repository.
- The build recognises the archive (`libs/rhi/cmake/vitagl_identity.cmake`) from its SHA-256 or its sidecar and logs `vitaGL archive <sha>: direct compressed uploads <0|1>, verified shader cache <0|1>`. A `TEXTURE_UPLOADS_SPEEDHACK` archive gets the direct compressed uploader, which owns each compressed level's source bytes until the GPU has read them. An archive the build cannot identify (no listed SHA-256, no sidecar) uses the stock upload path with a warning, and its shader cache stays off when its serialization is unverified. A Razor archive (`razor-cpu`, `razor-gpu`) in a build with `JSRF_VITA_RAZOR=OFF` stops the configure. Without `JSRF_VITAGL_LIBRARY` the build links VitaSDK's installed vitaGL, which is correct but slower.
- A failed texture upload stops the renderer with `texture <id> mip <n>: <reason>`; there is no RGBA fallback for compressed textures.
- The translation compiles at `-Os` on the Vita (after the build type's `-O3`): about 9.8 MB of text against 12.5 MB at `-O2`, and a faster game thread. Desktop builds keep their flags.
- `JSRF_RECOMP_DIR` must hold a translation written by this checkout's recompiler. An older one stops the configure with `the translation predates the current recompiler; re-run tools/recomp`: rebuild `win-x64-debug` with `-Xbe` (or run `tools/recomp/recomp.py`) to write it again.
- The GLES2 state cache is on by default on the Vita (below). The native vertex kernels are used by default when `native_vertex_kernels.cpp` (written by `native_vertex_generator`, see the native vertex path below) sits beside the translation's folder, as `$JSRF_RECOMP_DIR/../native_vertex_kernels.cpp` (for example `build/win-x64-debug/native_vertex_kernels.cpp`); the script logs `vita build: native vertex kernels from <file>`. An explicit `JSRF_NATIVE_VERTEX_SOURCE`, even empty, wins.
- The shader cache lives in `JSRF_VITA_SHADER_CACHE_DIR` (default `ux0:data/jsrf/shaders-fvl`, or `ux0:data/jsrf/shaders` when the build sets `JSRF_FAST_VERTEX_LOWERING=OFF`, because the bounded vertex lowering adds program pairs that only a folder seeded with them holds; it must be `ux0:data/jsrf/<name>`). `JSRF_VITA_SHADER_CACHE_TAG` (default empty: the namespace every earlier build used) adds words to each record's driver identity, so builds that must not share records keep apart. Give each driver identity its own directory.
- **Ship or warm the shader cache.** On an empty cache the first run compiles the generic combiner interpreter for about 300 s at renderer start, and a new gameplay pair can stall the render thread for over 30 s, long enough to trip the game's own I/O timeouts: the game then stops on its fatal-error path and writes `JSRF_FATAL.ERR`. A production install must ship or seed its cache (`JSRF_VITA_SHADER_SEED_DIR`, below) or make one warm-up run through the game before play.

At boot the production host logs its native hot paths after the decompiled functions (spec M16-D16), each after checking its original's entry bytes, and only when the game rows it calls are selected (none of them with `--replacements none`):

    native model walker: 0x0005E9B0 with eight selected typed helpers
    native collision gather: 0x000163D0 with six retained helpers
    native material record: 0x0005C840 with four selected typed helpers
    native attachment: 0x00015520 with nineteen selected typed helpers

On the devkit this build boots to those lines in about 3.9 s and sets the clocks to 444/222/222/166 MHz. With a warm cache, warmed gameplay runs at about 34 fps and the intro and menus at full speed (59.92 fps); since the game runs one logic tick per presented frame, gameplay plays at about 57% speed. See [the full-speed facts](docs/superpowers/notes/2026-10-16-m16-full-speed-facts.md) and [the measured history](docs/optimizations.md).

**The opening route is device-verified; M15 measured it very slow, M16 much faster.** TMServer renders the logos, warning, title and garage in Console Size mode. The corrected default-override GLES2 route and no-override null route each match all 3,597 PC reference hashes; corrected guest-memory dumps also match byte for byte. The latest queue/pacing/error-propagation package separately matches all 3,597 reference frames with the null renderer. A private bounded-storage run drives the New Game menu and garage dialogue with remote buttons, then exits through the two-second Start/Select chord. The production bounded queue renders through frame 3,597 and opening gameplay, then exits normally. With warm shaders, audio enabled and no hash calculation or private observers, production title/menu windows measure 1.62–1.79 fps and garage-dialogue windows 0.41–0.47 fps; later camera views reach 0.77–0.85 fps. M16 raised these: the production build above runs warmed gameplay at about 34 fps and the intro and menus at full speed; other levels and a separate retail Vita remain untested. See the [device findings](docs/superpowers/notes/2026-10-09-m15-device-validation.md) and [timing baseline](docs/superpowers/notes/2026-10-10-m15-performance.md).

The smoke exercises remote buttons, triggers, sticks and all four touch regions. Native CPU isolation and the fixed guest allocation pass on the device. Hardware audio output accepts nonzero title buffers; physical audibility remains unverified. All three native programs cold-compile and cache on the 512 KiB launcher stack; the O1 combiner takes about 290 seconds in Console Size mode. Warm launches load the cache. The smoke uses a 1 MiB stack after a measured compiler overflow at its original 256 KiB. These are tested profiles, not an O1/O3 performance comparison.

Install the VPK with VitaShell, or launch an extracted package's full host `eboot.bin` path with TMServer's `psp2run /device:host0`. vitaGL needs the runtime shader compiler `libshacccg.suprx` in `ur0:data/` or `ur0:data/external/` (the user extracts it from their own Vita; without it the log names the program that did not compile). The smoke app is meant to:

- draw a spinning, checker-textured quad through the register-combiner program into a 128×128 target texture, and show that target in the middle of the 640×480 frame, which is scaled to the 960×544 screen with its 4:3 shape kept;
- light one square per Xbox pad button along the bottom (the D-pad, Start, Back, the thumbstick clicks, then A, B, X, Y, Black, White and the triggers), with ×/○/□/△ mapped to A/B/X/Y, L/R to the triggers, rear touch halves to White/Black, and the front panel's lower outer quarters to the stick clicks (M15-D7), and move a small white square with the left stick;
- play a 440 Hz tone;
- write what it did to `ux0:data/jsrf/smoke.log` (the GLES2 device, the audio device, each change of the buttons held, any renderer error);
- quit when Start and Select are held together for two seconds.

The native host reads `ux0:data/jsrf/game/default.xbe` and the extracted game files in the same folder. It stores saves under `ux0:data/jsrf/userdata/`, writes `ux0:data/jsrf/jsrf.log`, reads optional settings from `ux0:data/jsrf/jsrf.cfg`, and defaults to GLES2 and to logic catch-up of up to 3 game ticks per shown frame (`--catch-up 1` in `jsrf.cfg` or on the command line turns it off; `--deterministic` runs without it). Settings use the same one-option-per-line syntax as `--options`; malformed config is reported in the default log. Holding Start and Select for two seconds exits with `user quit` (code 0). Through TMServer, the devkit has completed the full 3,597-frame null run with PC-identical hashes and the default-override GLES2 route in Console Size mode. The combined renderer fixes eliminate the observed GXM transfer and vertex-program allocation errors; a garage screenshot shows textured scenery, characters and dialogue. A separate compressed-mip probe passes with matching uploaded bytes. The corrected default-override GLES2 run matches all 3,597 PC reference frames and exits 0 with no skipped draws. Its frame-2,161 dump matches the PC byte for byte; protected probes show the logos, warning, garage dialogue and playable scene.

The Vita renderer caches its three common linked programs, admitted direct combiner programs and experimental NV2A vertex/fragment pairs under `ux0:data/jsrf/shaders-fvl/` (`ux0:data/jsrf/shaders/` without the bounded vertex lowering, or `JSRF_VITA_SHADER_CACHE_DIR`). It logs misses, writes and hits; source, layout, driver or compiler-profile changes, incomplete files and rejected binaries cause source compilation. Caching is enabled for a verified vitaGL archive: VitaSDK's installed one, the listed devkit archives, and any `build_vitagl.sh` archive of the pinned revision and committed patches; another archive compiles at each start until its format is verified. Deleting that cache folder forces a cold compile. Cold compilation and three warm hits rendered the smoke scene on the devkit. Native cold compilation also completes in Console Size mode on its 512 KiB launcher stack; the generic combiner compile takes about 290 seconds.

GLES2 stage and combiner specializations share up to eight configurations per renderer, including rejected compile attempts. Keys include the complete fragment structure; numeric alpha reference, LOD bias and colors remain current-draw uniforms. Stage programs preserve the two-stage equations and byte alpha test while removing unused operations and texture reads. Only fixed-function draws initiate stage admissions; transformed draws and native CPU fallbacks can reuse an existing stage entry, while new keys retain the generic shader to avoid crowding out fixed materials and combiners. Programs stay alive until GPU completion at shutdown. Unsupported state, compiler/allocation failure, the admission policy or a full cache uses the generic interpreter and reports `GLES2 stage fallback: <cause> (total <count>)` or `GLES2 combiner fallback: <cause> (total <count>)` once per distinct cause. The total counts both fragment fallback kinds. Known configurations continue using their direct programs after the cache fills. With Vita GPU qualification enabled, cold specialized stage pairs queue for the next startup alongside native vertex pairs, preserving each vertex compiler profile. SDL GPU retains the uniform-driven interpreter. Actual-game stage performance qualification remains pending.

`JSRF_GLES2_STATE_CACHE` defaults to ON on the Vita and OFF on every other
platform (spec M16-D15). It suppresses repeated public GLES2 program binds and
exactly equal complete pipeline state. Uniforms, samplers, vertex uploads and
fallback decisions retain their existing paths; VitaGL flags and memory budgets
stay the same. Set `-DJSRF_GLES2_STATE_CACHE=OFF` to restore the original GL
calls (or ON for a desktop qualification build). GPU152's combined private
candidate skipped 398 program binds and 541 pipeline blocks (5,920 setters) per
late frame; the measured M16 production configuration runs with it.

With `scripts/vita_build.sh`, set `JSRF_GLES2_STATE_CACHE=OFF` in the environment
to turn it off. The script accepts ON/OFF/1/0 and explicitly configures ON when
unset, including when reusing a build directory previously configured OFF.

`JSRF_GLES2_NONDEPENDENT_READS` (spec M16-D2b) also defaults to OFF on every
platform. ON lets the direct stage and combiner programs read a texture varying as
it arrives, so the Vita's GPU can prefetch the texel: a stage drops its LOD-bias
argument when the bias cannot change the texel (zero, or a texture sampled without
mipmaps with equal min/mag filters, which includes the game's partial mip chains),
and an NV2A combiner stage drops PROJECT2D's divide when its vertex program never
writes that coordinate's w. Both facts are part of the program key, so a draw whose
bias or w matters keeps them. Offline psp2shaderperf on the device's translated
programs counts every read dependent today; without the bias and divide the reads
become non-dependent and the two retained direct combiners drop from 79 and 71 to 53
and 44 cycles (O1). Program sources, and so persistent pair identities, change only
with the option ON: the affected pairs compile cold once (see the M16-D2b device
qualification). With `scripts/vita_build.sh`, set `JSRF_GLES2_NONDEPENDENT_READS=ON`
in the environment; the script accepts ON/OFF/1/0 and configures OFF when unset.

Draws whose fragment is still a generic interpreter are counted. An NV2A pair whose
direct source is refused reports `GLES2 generic combiner fallback: <reason>` (or
`GLES2 generic stage fallback: <reason>`) once per pair, and every 600 frames and at
render-loop exit `GLES2 generic fragment draws: <n> of <total> (NV2A pairs <p>),
<v> vertices` counts all generic-interpreter draws (fixed-path fallbacks and point
pairs included) and the vertices they submitted.

For a quick check without a GL driver or game data, configure
`tests/cmake/gles2_state_cache` into a fresh private directory, build, then run
ctest. Leaving the option unset tests the default; passing `=1` tests suppression
and `=0` tests the original emission. All three configurations pass the actual
public backend's call-sequence and owner-reset fixtures.

`JSRF_FAST_VERTEX_LOWERING` defaults to ON for the Vita build and OFF on every
desktop preset (spec M16-D3a). It is not tied to one
renderer: the GLES2 backend and the native gxm renderer read the same compile
definition. (Its first name, `JSRF_GLES2_FAST_VERTEX_LOWERING`, still works as a
deprecated alias that sets the new option; CMake and `scripts/vita_build.sh` warn
when it is used, and the new name wins in the script when both are set.) Set
`-DJSRF_FAST_VERTEX_LOWERING=ON` (or the environment variable of the same
name for `scripts/vita_build.sh`, which accepts ON/OFF/1/0) to turn it on for a
desktop build or, with `OFF`, off for a Vita build. NV2A vertex programs then also get a bounded-arithmetic GPU program,
about 3.4x fewer GPU instructions at the current O1 profile in offline measurements,
and draws whose vertex attributes and constants are all finite within 2^24 use
it; other draws keep the strict program. The proof runs once per draw on the
render thread, over the draw's bytes in the frame arena (about 2.7 ms per heavy
frame of a Cortex-A9 core that is not the game thread). Device qualification
(docs/superpowers/notes/2026-10-17-fvl-default.md): on the devkit, with
the frame recordings reserved once, FVL ON beats the strict build in the heavy
scene (+0.1 to +0.25 fps), the garage (+5.9 to +7.0) and gameplay (+4.3 to
+5.0), ties it in the 60 fps intro, and had no allocation failure in 10 runs. The production shader cache folder therefore
defaults to `ux0:data/jsrf/shaders-fvl`, and a production seed must be collected
with the lowering on (below): a pair missing from it compiles on the device,
minutes on the render thread.

The native Vita target reserves the full 161 MiB guest block and uses a 40 MiB newlib heap, three 8 MiB frame-arena memblocks (spec M17-D5a: the frame recordings' arenas, outside the heap, which held them before and was 64 MiB, so user RAM is unchanged), a 512 KiB launcher stack and at least 256 KiB per guest host stack, based on the PC measurements in `docs/superpowers/notes/2026-10-09-m15-memory.md`. The boot logs `Vita frame arenas: 3 x 8388608 bytes USER_RW_UNCACHE (arena 8384512, guard 4096): the gxm renderer draws them in place` (`USER_RW` under `--renderer gles2` or `null`), and a block that cannot be allocated stops the start with exit code 1 (`Vita frame arenas: cannot allocate block <i> ...`). Its vertex pool has two workers. These budgets fit the tested full GLES2 route on the devkit in Console Size mode; other levels and a physical retail unit remain untested. Successful native exits log `arena budget` with peak reserved/committed bytes and the highest guest end address; Windows builds also log committed `host stack` backing, and debug builds log `host heap` allocation high water. Every native boot checks CPU thread-local isolation on two concurrent host threads. An allocation failure reports the guest block's full byte count and exits with code 1.

The native Vita host logs FPS and game QPC drift every 30 presented frames; desktop hosts retain 600-frame windows. When logic catch-up is on (`--catch-up` above 1, the Vita's default outside `--deterministic`) each line ends `, game <T> ticks/s`: the game's pacing-mode-0 logic ticks per real second over the same window (the prefix `frame <n>: <fps> fps, game QPC drift <x>%` is unchanged, so scripts that match `frame (\d+): ([\d.]+) fps` still work). Without the hook the suffix is omitted. Every line then ends `, tick <k>`, the game's own tick counter (spec M18-D10). With catch-up on, the shown rate is no longer the game speed: 38 fps shown at 59.9 ticks/s plays at full speed, so a device median by presented-frame index no longer lines up with scene time, and speed comparisons need ticks/s (or `--catch-up 1` for the old measurement); select such a window by the tick field. Use warm runs without hash calculation, protected probes or private observers for speed measurements. In unpaced deterministic mode, QPC drift reflects virtual time versus wall time.

M16 optimization is in progress. The direct GLES2 combiner generator passes CPU-reference pixel checks on Windows and all six synthetic devkit cases (1,960 assertions); [the profile note](docs/superpowers/notes/2026-10-10-m16-profile.md) records the driver fixes and limits. The integrated direct-combiner opening route matches all 3,597 PC hashes. A separate warm run measures about 3.5–3.6 fps in late title/garage windows with audio and no hashes or probes. GPU vertex lowering and the real-time criterion remain in progress.

The GLES2 opaque-alpha candidate certifies a narrow unlit two-texture material from uploaded mip alpha and owned vertices. Qualified draws use an otherwise identical shader without the alpha comparison; cold or saturated variants keep the original generic shader. `GLES2 opaque certificate: <n> draws` reports how many draws the certificate held for, counted before a program is chosen (spec M17-D20; the gxm renderer counts the same draws), alongside the vertex counters. It preserves blending. Separate warm actual JSRF CPU/GPU trials measured about 15 fps in the garage, roughly 14% above the matching 13.3 fps baseline; full production and 60fps checks remain open. See [certificate checks and device qualification](docs/superpowers/notes/2026-10-12-m16-opaque-alpha.md).

On the Vita, jsrf-native sets the highest standard clocks: ARM 444, bus 222, GPU 222 and GPU crossbar 166 MHz (spec M16-D10; the GPU's default is 111 MHz). It sets them right after the renderer starts, because the GPU clock reads 0 until vitaGL has powered the GPU, and setters called before that return success and change nothing. If the GPU still reads below 222 MHz, it tries the power configuration modes C (0x00010880) and then B (0x00000800; B turns WLAN off), logging each as `Vita clocks: configuration mode <C|B> (0x...) returned 0x...; GPU <n>, crossbar <n> MHz`. On the devkit the clocks took the warmed frame rate from 17.45 to 29.49 fps. `--stock-clocks` (or a `--stock-clocks` line in the Vita configuration) keeps the device's clocks, for comparisons with earlier measurements. The log's `Vita clocks after renderer: ARM ..., bus ..., GPU ..., crossbar ... MHz` line records the clocks in effect, and a `Vita clocks: setting ... failed` warning names a setting the system refused.

For GPU vertex execution, use `--renderer gles2 --gpu-vertices` (or put `--gpu-vertices` on its own line in the Vita configuration). NV2A draws retain raw owned vertices/constants and run GPU vertex programs paired with the stage or combiner shader. GLES2 performs no numeric interval admission and has no automatic CPU vertex fallback. Structural frame/layout/index validation remains. Missing shader support, compiler/link failures and pair-budget exhaustion report an explicit error; they do not switch to CPU execution. GPU-enabled recording also reports unsupported layouts/snapshot creation rather than expanding vertices on CPU. Without the option, other backends and explicit reference runs retain their existing CPU recording path.

Ordinary Vita gameplay compiles a cold pair once on the render owner and saves its verified binary cache; cold compilation can stall the first encounter. Deterministic guest-token runs require startup-warmed pairs and report a cold missing pair. Existing deferred plans still warm before guest startup. Exact source/layout/fragment/point/compiler identities and the 32-pair budget remain. `GLES2 vertices: GPU draws <n>, CPU fallbacks 0` reports renderer counts every 600 frames and at render-loop exit. GPU arithmetic regressions use explicit CPU references; removal of the old proof is not full-game output or performance qualification. [GPU-only design and validation](docs/superpowers/specs/2026-10-14-m16-gpu-only-vertices.md).

The [CPU experiment note](docs/superpowers/notes/2026-10-10-m16-cpu.md) records matched device timings, strict batch-reference checks and ideas from the MH3 port. Component pruning and shared broadcasts gave no useful whole-frame gain and were removed from the runtime; the broader parity tests remain. A [successful-range proof-cache trial](docs/superpowers/notes/2026-10-12-m16-vertex-proof-cache.md) also remains rejected: its isolated Vita gain did not carry into actual JSRF, so the public admission path is unchanged.

Private post-queue-repair trials combine the unpinned recording producer, exception-safe admission workers and vitaGL scratch buffers. CPU92 reports 5.79 FPS at frame2401 versus CPU87's 4.79, an exploratory 20.88% gain. Matching audio-active GPU93 loads in Razor without native data errors or warnings. Producer core0/core2 pinning and two further proof-fold candidates are rejected. Current-JSRF-Captures.md in Desktop/jsrf-razor links the own-symbol CPU92/GPU93 packages; scene identity, host/CDRAM memory, images/hashes/audio and stable 60 remain unqualified. See the [placement, scratch-buffer and proof results](docs/superpowers/notes/2026-10-12-m16-producer-and-scratch-pipeline.md).

A private four-vertex admission scan passes exact device checks and the unchanged local performance gates: 27.74% lower isolated scan cost and 5.52% lower combined admission/native fallback cost. Actual JSRF CPU98 reports 6.00 FPS at the exploratory frame2401 window; sustained performance remains unqualified. Read-only draw/proof censuses reject broad proof caching, and marker-density/priority controls show no overall gain. See the [actual-game census and scanner evidence](docs/superpowers/notes/2026-10-12-m16-draw-census-and-four-vertex-scan.md). Detailed CPU92/GPU93 captures remain available with their own symbols.

Actual JSRF CPU102 resolves `sceClibMemcpy` at 13.14% of PC samples and `sceClibMemset` at 2.10%. Exact-byte device copy trials reject a general NEON replacement; a bulk CDRAM subset improves, while main RAM regresses. Own CPU trace/symbols and the existing GPU pairs remain available. See the [kernel copy evidence](docs/superpowers/notes/2026-10-13-m16-kernel-copy-hotspots.md).

Actual JSRF CPU103's bounded copy census attributes 39.87% of copied bytes to draw-buffer uploads and 32.93% to frame-arena append. The upload destinations are confirmed uncached main RAM. A fresh CPU trace and own symbols are retained; observer timings are excluded from FPS comparisons. See the [copy caller and memory-placement evidence](docs/superpowers/notes/2026-10-13-m16-copy-caller-census.md).

Actual JSRF CPU104/GPU105 test one frame upload with draw-relative GPU buffer views. Draw setup becomes cheaper, but the captured full frame shows no overall gain; the renderer default remains unchanged. Both raw traces retain their exact symbols, and the GPU model loads without native errors or warnings. See the [upload-view trial](docs/superpowers/notes/2026-10-13-m16-upload-views.md).

Actual JSRF CPU106/GPU107 overlap admission workers with renderer setup. Three complete CPU frames confirm scheduled worker/upload overlap and a lower captured execution mean, with own CPU/GPU traces and clean native GPU loading. Sustained FPS and production correctness remain unqualified. See the [joined setup-overlap evidence](docs/superpowers/notes/2026-10-13-m16-admission-setup-overlap.md).

Actual JSRF CPU108/GPU109 test native CPU fallback across the existing workers. Exact device replay passes and the isolated loop improves by about60%, but actual frame time and FPS regress; the candidate is not adopted. Own raw traces and symbols retain delayed worker-start evidence. See the [fallback worker trial](docs/superpowers/notes/2026-10-13-m16-fallback-workers.md).

Actual JSRF CPU110/GPU111 test a worker priority boost limited to fallback draws. Workers start promptly, but the caller remains delayed and frame time still regresses. Raw traces and exact symbols remain available; the next control targets the caller during the same joined scope. See the [scoped priority evidence](docs/superpowers/notes/2026-10-13-m16-scoped-fallback-priority.md).

In jsrf-native, the logged QPC drift compares Xbox-scaled runtime ticks with the same host monotonic clock. Values below 0.005% print as 0.00%; this is a clock-conversion consistency check, not independent game-clock or frame-pacing validation. The hybrid host instead samples the patched game QPC entry.

Actual CPU117 shortens captured render/admission scopes but lowers logged game FPS; its matching GPU118 captures before a named worker-priority restoration failure. Neither is adopted. See the [admission-priority traces and failure](docs/superpowers/notes/2026-10-13-m16-admission-priority.md).

Actual CPU114/CPU116 reuse one diagnostic executable with different capture windows; GPU115 retains matching source and its own symbols. The captured caller-and-worker fallback has short completion tails, while admission/setup remains the larger bottleneck. The earlier CPU112 exit remains unresolved. See the [diagnostic repeats and retained traces](docs/superpowers/notes/2026-10-13-m16-caller-fallback-diagnostics.md).

For faster devkit iterations, set `JSRF_VITA_BUILD_TARGET=native-self` when running `scripts/vita_build.sh`; this builds `host_native/jsrf.self` (or `jsrf_razor.self` with Razor enabled) and its matching `jsrf-native` ELF without packing VPKs. The normal build still packs all packages. Reuse the captured `JSRF_SSE_ESTIMATE_PROFILE` from the PC used for the reference hashes to avoid recapturing it on every build.

All decoded NV2A vertex arithmetic operations now have CPU reference, batch,
native C++ and GLSL implementations, including DPH/DST/RCP/EXP/LOG/LIT.
Desktop/Vita GPU comparisons and portable tests pass; complete vertex outputs,
exceptional intermediate domains and platform pipeline qualification remain
in progress. See [operation contracts and evidence](docs/superpowers/notes/2026-10-10-m16-vertex-ops.md).

For a devkit with host0 serving, the Vita GLES2 build can optionally read shader seeds by setting `JSRF_VITA_SHADER_SEED_DIR="host0:jsrf-shader-seeds/2cf"` when running `scripts/vita_build.sh` (or passing the same CMake option). The default is empty/disabled, and nonempty values require a Vita build. Roots are at most 128 characters and use nonempty letters/digits/underscore/hyphen components; dots, empty components, quotes and backslashes are rejected. The normal ux0 cache is tried first. Only a bounded read failure can try the exact computed seed filename; readable corrupt records, identity/SDK validation failures and import errors retain the existing source fallback. Seed records still pass full current driver/source/bindings/profile and binary validation. Seeds remain read-only, without promotion to ux0, scanning or a larger memory budget. This option does not verify an arbitrary vitaGL archive or change compiler settings. Keep private shader records outside the repository.

#### Preparing the Vita's shader cache offline

On the device, vitaGL compiles a GLES2 program pair the first time the game draws with it, on the render thread, and some pairs are very expensive there: on an empty cache the production build spent 300 seconds on the generic combiner pair at renderer start, stalled the renderer 35 seconds on a gameplay NV2A pair (which tripped the game's own fatal path), and on the next run compiled another NV2A pair for 200 seconds until the 64 MiB newlib heap ran out. The cache in `ux0:data/jsrf/shaders/` only helps after a compile succeeded on the device. `tools/shaderseed/` prepares the cache's records on the PC instead, so the build finds each pair it needs (`shader cache: hit ...`) and compiles nothing during play. Every folder below holds data derived from the game's shaders: keep them all outside the repository. The formats and the evidence for each step are in [the offline shader seed note](docs/superpowers/notes/2026-10-16-m16-offline-shader-seed.md).

1. **Collect the pairs.** A record is named by the FNV-1a 64 key of the build's driver string and the pair's identity (its exact GLSL sources, ordered attribute bindings and strict NV2A profile), so the identity is what has to be known. The PC host writes the identity of every pair it builds with `--shader-identities` (above); play or script as much of the game as possible with the device's renderer settings:

   ```powershell
   build\win-x86-release\host\jsrf.exe --xbe <default.xbe> --userdata <a copy of the warm userdata> --renderer gles2 --gpu-vertices --shader-identities <ids-run> --input-script <script> --run-for 900
   ```

   The identities do not depend on the PC's driver: a PC run of the device's input route gives exactly the keys the devkit logged. They do depend on the bounded vertex lowering, which adds a bounded twin of the strict pair for every NV2A vertex program a draw can prove bounded: build the PC host with `-DJSRF_FAST_VERTEX_LOWERING=ON` (a production Vita build has it on by default) and run it deterministically (`--deterministic`; a free-running run admits a pair or two differently), or the seed lacks the bounded pairs and the device compiles them cold. Such a build also logs the strict pair of every bounded pair it admits, without compiling it: which of the two a draw takes depends on its data (any bound constant, any float lane it reads), so a program that always qualified in the PC run can still need its strict pair on the device, where compiling it cold takes minutes. Records and warm-up plans from earlier device caches carry their identities too. Gather everything into one folder (older identity formats, which no current build asks for, are skipped):

   ```powershell
   python tools/shaderseed/shaderseed.py collect --out <ids> <ids-run>... <copies of device caches>...
   ```

2. **Build vitaGL's translator for the PC.** The device translates GLSL to Cg with vitaGL's own translator before compiling; the PC uses the same code. With the production archive's checkout from `bash scripts/build_vitagl.sh <vitagl-out> production` and MinGW `gcc`/`g++` on `PATH` (Strawberry Perl's works):

   ```powershell
   python tools/shaderseed/build_translator.py --vitagl <vitagl-out>/source --out <translator>
   ```

   It checks every translator file against vitaGL ed51b21's bytes first.

3. **Prepare the records** for the target build's driver string: its vitaGL archive's SHA-256 (the `archive_sha256` line of `libvitaGL.a.jsrf`), the compiler settings in `libs/rhi/src/gles2/vita_compiler.h`, and its `JSRF_VITA_SHADER_CACHE_TAG` (`--tag`, empty by default):

   ```powershell
   python tools/shaderseed/shaderseed.py prepare --identities <ids> --archive-sha256 <sha256> --out <seed> --work <work> --translator <translator>/translate.exe --psp2cgc <PSP2 SDK>/host_tools/bin/psp2cgc.exe [--reuse-from <device cache copies>... --reuse-archive <sha256>...]
   ```

   Each identity becomes `<seed>/<key>.bin`, from one of two sources, listed in `<seed>.manifest.json`:
   - **reused**: a record the device compiled itself for the same identity, under a build whose vitaGL archive is named by `--reuse-archive` (same vitaGL revision, VitaSDK vitaShaRK and compiler settings), re-keyed to the target driver. Its program is byte for byte what the device's compiler and vitaGL's serializer write; the tool accepts it only when every such record agrees and its bytes are exactly vitaGL's serialization of its own two programs;
   - **compiled**: translated, compiled with the PSP2 SDK's `psp2cgc` at the device's options (O1, CgFX, warning level 0, fast math off for a strict NV2A vertex stage) and serialized as vitaGL does. The SDK's compiler (3.5 build 13276) is not the device's (build 13225): its programs are equivalent, but their headers carry its own version stamp and GUIDs, so these records are valid rather than byte-identical. `--compile-all` also compiles the reused pairs and records how the two compare.

   Large strict NV2A vertex programs take up to a few minutes each in `psp2cgc`; `<work>` keeps every compile (by identity, with bare file names, so the same inputs give the same records from any folder), and a rerun only compiles new pairs.

   **Faster fragment programs (O3).** The device compiles at O1. `--fragment-optimization 3 --tag offlineFragment=qualifiedO3-runtimeO1` also compiles each fragment program at O3 and uses it where it binds exactly as the O1 program of the same Cg does (the same parameter dictionary, program and texture-unit flags and varyings; spec M16-D15, `seedlib.interface_differences`), replacing only the fragment stage of the reused or compiled record; the generic combiner interpreter does not qualify and stays O1. Such records are not what the device's compiler would write, so the tool refuses them without a tag: build the device with `JSRF_VITA_SHADER_CACHE_TAG="offlineFragment=qualifiedO3-runtimeO1"` and its own `JSRF_VITA_SHADER_CACHE_DIR` (for example `ux0:data/jsrf/shaders-o3f`), prepare for that tag, and stage into that folder. The check is structural, as for Codex's earlier O3 fragments; on the device, deterministic probe runs of the two seeds drew byte-identical frames (280 of 280, logos to 100 virtual seconds of garage gameplay), and the O3 seed is the production choice: warmed gameplay 34.96 fps against 27.71 with the O1 seed, the intro at 59.95 (`docs/superpowers/notes/2026-10-16-m16-offline-shader-seed.md`). `--shaderperf <PSP2 SDK>/host_tools/bin/psp2shaderperf.exe` records both programs' static cycle estimates in the manifest.

4. **Check** the seed against the target driver, and with the device's own decoder built for the PC:

   ```powershell
   python tools/shaderseed/shaderseed.py check --seed <seed> --archive-sha256 <sha256>
   g++ -std=c++17 -O1 -static -I libs/rhi/src tools/shaderseed/check_records.cpp libs/rhi/src/gles2/program_cache.cpp -o <check_records>.exe
   <check_records>.exe "<driver string from the manifest>" <seed>/*.bin
   ```

5. **Stage** the records into the device's cache folder through TMServer (the game not running). A record the device already wrote for the same key is kept unless `-Replace`:

   ```powershell
   ./scripts/vita_shader_seed.ps1 -Seed <seed> [-Directory ux0:data/jsrf/shaders-fvl]
   ```

   The default folder is the production build's (`shaders-fvl`; a build with `JSRF_FAST_VERTEX_LOWERING=OFF` uses `ux0:data/jsrf/shaders`). For a tagged build, give its folder, which must hold its bounded pairs as well: `-Directory ux0:data/jsrf/shaders-o3f-fvl` (the folder the devkit qualification of the bounded lowering used, built with `JSRF_VITA_SHADER_CACHE_DIR=ux0:data/jsrf/shaders-o3f-fvl` and the tag above). A devkit build configured with `JSRF_VITA_SHADER_SEED_DIR="host0:<dir>"` can read the same files from `<dir>` under the host0 root instead, without copying.

6. **Verify** on the device: the log shows `shader cache: hit ux0:data/jsrf/shaders-fvl/<key>.bin` (your build's folder) for each pair and no `shader cache: miss`. `./scripts/vita_shader_seed.ps1 -Fetch <folder> -Keys <key>,...` copies records the device wrote back to the PC, and `python tools/shaderseed/shaderseed.py compare --seed <seed> --fetched <folder>` reports whether they equal the seed's byte for byte.

A pair no collected run reached is still compiled on the device when the game first draws it; collect from more of the game and repeat steps 3 to 5.

**The GXM device fixtures (`apps/gxm_smoke`, spec M17-D15.3).** A Vita app that runs synthetic frames through the product's native renderer (`rhi::create_gxm_renderer`) and checks the pixels it drew, read back through the renderer's own test-only read-back (`Backend::read_color_image`: a 2D-engine copy of the back buffer into the probe buffer, waited on, never `sceGxmFinish`). It checks the blend factors, operations and write masks, textures, samplers, stages and combiners, depth/stencil state, 640x480 render targets, lines, points, resource commands and the fixed-function and pre-transformed vertex programs against independent CPU references (2/255 for colour; discrete decisions exact), NV2A vertex programs in both lowerings, strict and bounded, exactly against `xshader::run` and hand-worked bytes (RCC of signed zeros, the zero-product rule with -0 factors, a -0 addend, infinities and NaNs, the DP4's left-to-right sum, and relative constant reads in and out of c[-96..95]; `nv2a_vertex_checks.cpp`), where NV2A, pre-transformed and fixed-function draws land and sample to a quarter pixel (edges and one texel a pixel at GL's pixel and texel centres, the fixed-function viewport at the NV2A screen-space offset; `raster_offset_checks.cpp`), and that teardown gives back every byte. It needs no build-time shader folder; it needs a bank at run time:

```bash
JSRF_VITA_BUILD_TARGET=gxm-smoke bash scripts/vita_build.sh
# Optional optimized CPU/GPU capture hooks and symbol-preserving SELF:
JSRF_VITA_RAZOR=ON JSRF_VITA_BUILD_TARGET=gxm-smoke bash scripts/vita_build.sh
```

The app opens `ux0:data/jsrf/gxm-smoke-bank.bin` (not the game's bank) in strict mode: the first draw whose program is missing fails the run, and the missing keys are written to `ux0:data/jsrf/gxm-smoke-misses.txt`. A bank for these fixtures is built from the programs their frames use. The frames and checks are portable C++ (`apps/gxm_smoke/fixture_suite.cpp` and the `*_checks.cpp` files), so the PC target `gxm_smoke_collect` runs the very same suite on the bank collector's key derivation, in the renderer's own order (`KeyDeriver::apply_uploads`, each draw, `apply_destroys`; the normal keys only, since the app never sets `--gxm-gles2-compat`), compares no pixel, and writes one `.gxmkey` identity file per distinct key. `tools/gxmbank/gxmbank.py` turns the folder into the bank; the fixtures need no game program, so there is no `--xbe`. Build both with the same `JSRF_FAST_VERTEX_LOWERING` value as the Vita build that will load the bank (the Vita build has it on by default, the desktop presets off; a desktop build for the fixtures' bank adds `-DJSRF_FAST_VERTEX_LOWERING=ON`):

```powershell
build/win-x64-debug/apps/gxm_smoke/gxm_smoke_collect.exe <ids-folder>
python tools/gxmbank/gxmbank.py build --work <work> --identities <ids-folder> --bank <gxm-smoke-bank.bin> `
    --emit-tool build/win-x64-debug/libs/rhi/gxm_emit_tool.exe --psp2cgc "<PSP2 SDK>/host_tools/bin/psp2cgc.exe" --jobs 8
```

Copy the bank to `ux0:data/jsrf/gxm-smoke-bank.bin`. The identity folder, the work folder and the bank must lie outside the repository (the collector and the builder refuse a path inside it); they hold no game data, but they use the formats that do. A second `gxm_smoke_collect` run into the same folder writes nothing, and `--verbose` prints the checks' own progress lines. At the time of writing the suite submits 1,526 frames with 2,177 draws (as `gxm_smoke_collect` counts them) and needs 241 programs (34 fixed-function vertex, 20 NV2A vertex (eleven programs, nine of them in both lowerings), 155 combiner and 32 stage fragment programs) plus the five repository programs, about 164 KB. On the devkit (2026-10-18, DevKit Size, the FVL build and bank) every family passes, NV2A included, with no bank miss, and teardown returns every byte; the run patches 67 vertex and 223 fragment programs, so the app sets its own patched-program budgets (`GpuOptions::gxm_patched_vertex_programs` and `gxm_patched_fragment_programs`, 96 and 320; the game keeps 96 and 64) and a 32 MiB heap. The NV2A family found that the SGX takes an infinity for a NaN whenever a float is compared with itself, so every NaN test of the native Cg compares the bits as an integer (spec M17-D9). Texture filtering is the SGX's (M17-D1): it truncates the bilinear fraction to 64ths and selects mip levels by its own LOD, which is not GL's near a level boundary, so the filtered checks sample 1/256 of a texel past a texel centre and keep every LOD at least 0.2 from a boundary (`sampler_checks.cpp` records the measured rule). Not ported from the M16 diagnostic fixtures, which tested its own contracts: texture and vertex statistics, the poisoning of completed geometry, the scan-out read-back, its 32-program budgets, and every non-power-of-two texture or render-target size (the texture arena refuses the first, M17-D7, and the render-target budget holds three sizes beyond 640x480 and 960x544, M17-D3, so the fixtures keep to 640x480); the 17x13 and 9x7 target fixtures, the three-texel-wide RGBA fixture and the 129-image budget case are replaced by 640x480 targets and 2x2 and 16x8 textures.

The paragraphs below record the M16 diagnostic backend's device results (it is removed when M17 ends); the fixtures above no longer use it. Its own build, which still needs the offline compiler, is:

```powershell
./scripts/gxm_shaders.ps1 -Compiler "<installed psp2cgc.exe>" -OutputDirectory build/gxm-shaders
```

```bash
JSRF_GXM_SHADER_DIR="$PWD/build/gxm-shaders" bash scripts/vita_build.sh
```

The fixtures' build produces `build/vita/apps/gxm_smoke/jsrf_gxm_smoke.self`, or `build/vita-razor/apps/gxm_smoke/jsrf_gxm_razor.self` with its matching `jsrf_gxm_smoke` ELF. Stage the SELF as `eboot.bin` with the generated app's adjacent `sce_sys` metadata, then launch through host0. What follows in this paragraph is the M16 diagnostic backend's record, not the fixtures': GXP/SDB files and compiler/source/binary identity stay in ignored build storage; embedding rejects stale sources, binaries, symbols and relaxed profiles. The native app does not link vitaGL or its runtime shader compiler. Both pools pass geometry recycling, actual scan-out/black-bar/orientation checks, and 6.27 MB of vertex/index streaming through a fixed 768 KiB pool in one pass. Normal and Razor device checks now pass 948 submitted frames per geometry pool, plus specialized-bank contexts. Reference pixels cover all 11 blend factors, five operations and 16 write masks, plus persistent sampled RGBA8/BC1/BC2 textures, point/linear wrap/clamp, POT/NPOT layouts and same-frame updates. A fixed 4 MiB texture pool admits at most 128 image revisions and waits on fragments for retirement; unchanged textures upload once and reuse their storage. Native bilinear filtering failed the existing pixel tolerance, so linear sampling uses four point queries with float interpolation. Separate offline point and linear programs keep point sampling as one nondependent query. Four fragment families (color, point, linear and full combiner) retain at most 32 blend/mask variants each, with atomic budget rejection/recovery. Memory totals return exactly to baseline after teardown; these tests establish no game FPS gain. It ends with `GXM RHI checks PASS`; check that line and absence of `FAIL` because `psp2run` can return 0 when the application exits 2. These are synthetic ownership/state checks. `--renderer gxm` selects the M17 renderer (below), not this diagnostic, which the host never exposes: full NV2A, mipmapped textures, remaining sampler/primitive domains, native-host budgets and production parity/performance remain pending; raster state and RGBA8 targets are qualified below. See [GXM device facts and limits](docs/superpowers/notes/2026-10-10-m16-gxm.md).

The offline bank now contains twelve fixed programs, including the full M5 register-combiner path and three dedicated point vertex entries. Both normal and Razor devkit builds pass 162 CPU-reference pixel cases per memory pool within the unchanged 2/255 limit: general/final combiners, all register selectors, writable/read-only destinations, mappings, mux, constants, four texture stages, two fixed stages and alpha comparisons. The full path reuses persistent texture revisions; it adds no per-draw CDRAM image copy. `GXM patcher` reports actual shader allocations separately from the fixed 3 MiB fragment USSE reservation. A pressure check retains 32 native pairs and 32 fixed combiner/blend pairs, using 1,197,368 fragment USSE bytes and restoring all memory totals at teardown.

GXM points pass 144 raster/blend cases per memory pool on normal and Razor builds, including default size one, explicit 1/3/7-pixel sizes, indexed/generated inputs and buffer recycling. Native NV2A points retain compact inputs and export raw point size on the GPU; 24 native/CPU cases per pool match exactly, including textured full combiners. CPU fallback exports point size once per source vertex and packs it beside the fixed attributes. Explicit negative/nonfinite sizes reject rather than silently becoming size one. Default fixed points expand directly in the leased slot; native points add no expanded vertex copy. Complete regression contexts pass 1,460 frames / 1,538 scenes per pool and restore memory exactly. The optional `PointSize` layout is currently qualified only for the experimental GXM backend; desktop backends reject it before changing resources. Other-platform point integration, resource-only submissions and production/game gates remain open. See [point integration evidence](docs/superpowers/notes/2026-10-11-m16-gxm-points.md).

The generic combiner is a coverage baseline. Uncaptured synthetic full-screen submit/retire/readback checks take about 1.42 seconds for one stage and 5.33 seconds for eight at unchanged clocks; this is unsuitable for gameplay. A fresh Razor SGX capture is retained privately, and shader specialization and production profiling remain required. See [combiner correctness and cost evidence](docs/superpowers/notes/2026-10-10-m16-gxm-combiners.md).

The native Cg vertex emitter shares NV2A instruction semantics with GLSL. All 124 programs in the private census compile offline; 81 synthetic GXPs pass direct GXM device checks, including native FLOAT1–4/normalized-byte unpacking at compact and unaligned layouts. The diagnostic RHI API now submits owned NV2A draws through a private GXP bank, with full microcode matching, zero-stride undeclared inputs and at most 32 retained vertex/fragment pairs. 109 device pixel cases match the owned CPU reference exactly in both memory pools, including offscreen targets, depth comparisons, compressed textures and mip chains, material combiners and counted bank/numeric fallback; further layouts exercise cache-pressure fallback and geometry retirement. `GXM native vertex admission` reports GPU/CPU counts and separate bank, numeric and budget rejections. Complete pipeline/game qualification remains pending. See [native Cg evidence](docs/superpowers/notes/2026-10-10-m16-cg-vertices.md) and [actual RHI submission](docs/superpowers/notes/2026-10-10-m16-gxm-vertices.md).

The native GXM diagnostic supports depth/stencil comparisons, operations and masks, culling, viewport transforms with surface clipping and ordered independent clears. Normal and Razor devkit builds pass 362 raster reference frames per geometry pool. Clears stay inside the drawing scene; back-buffer depth/stencil history uses a persistent 1,536,000-byte uncached-main DF32/S8 backing. Passes without depth/stencil work skip its load/store, and an initial clear of both planes skips the old-history load. Zero color writes preserve alpha-discard depth/stencil effects. See [raster qualification](docs/superpowers/notes/2026-10-10-m16-gxm-raster.md).

Offscreen RGBA8 targets render and sample the same writable CDRAM image storage, with optional independent/shared D24S8 attachments backed by DF32/S8. Normal/Razor devkit checks pass 44 target frames per geometry pool with zero incremental CPU image traffic, covering NPOT chains, history, dropped/queued resources and budget recovery. Native color objects are bounded to 32; sampled/target images share the existing 4 MiB / 128-image budget. `GXM passes` reports scene/object counts, and `GXM depth history` reports scenes, forced loads and back-buffer backing size. Additional target formats/mips, production budgets and real-game qualification remain open. [Target qualification and capture limits](docs/superpowers/notes/2026-10-10-m16-gxm-targets.md).

Level-zero BC1/BC2 textures now stay compressed in native swizzled storage; dirty uploads reorder blocks directly into CDRAM and unchanged draws reuse them. Normal/Razor device builds pass 69 compressed references per geometry pool, including rectangular/NPOT/partial blocks, alpha/palette rules and same-frame revisions. The compressed-only checkpoint matched 55 native/CPU cases exactly; the sampler checkpoint below extends that coverage. See [compressed qualification](docs/superpowers/notes/2026-10-10-m16-gxm-compressed.md).

The native GXM diagnostic now samples RGBA8/BC1/BC2 mip chains with independent min/mag filters, point/linear mip selection, floating LOD bias and mirror addressing. The sampler checkpoint passed 639 references and 1,204 total frames per geometry pool; native/CPU probes matched 109 cases exactly, including nonconstant mip levels. The shared Cg helper is included in fixed/material bank identities, so changing it requires regenerating those banks. `GXM textures` includes `preserved mip bytes`, separating unchanged levels copied during queued COW from source uploads and initialization; static reuse uploads zero bytes and completed revisions update in place. Smaller sampler fixtures reduce full smoke iteration time from roughly 423 to 101 seconds without changing reference pixels or tolerance. Production/game qualification remains open. See [sampler qualification](docs/superpowers/notes/2026-10-11-m16-gxm-samplers.md) and [mip ownership](docs/superpowers/notes/2026-10-10-m16-gxm-mip-ownership.md).

GXM admits line lists and expands line strips directly into bounded U16 geometry slots, counting expanded traffic before submission. It also renders default and variable-size points, with owned CPU point sizes kept separately from ordinary vertices. Normal/Razor device checks pass 108 line and 144 point cases per pool; native/owned-CPU probes match 145 preceding cases and 24 point cases exactly. See [line qualification](docs/superpowers/notes/2026-10-11-m16-gxm-lines.md) and [point qualification](docs/superpowers/notes/2026-10-11-m16-gxm-points.md).

Empty and resource-only GXM submissions preserve the back buffer and display image, including after points and lines. The display pass explicitly restores triangle fill; device tests caught stale scan-out when point/line polygon mode survived a scene. Fourteen resource checks add five RHI drawing scenes and 12 uploaded texture bytes per pool; the nine resource-only frames add no leased geometry. See [resource qualification](docs/superpowers/notes/2026-10-11-m16-gxm-resources.md).

Fixed-function vertices now run matrices, directional lighting and texgen on GXM from compact typed inputs. Missing attributes use a small immutable default stream; no CPU vertex expansion or runtime shader compilation is added. Regenerate the offline fixed bank with `gxm_shaders.ps1` for its new thirteenth program. Fixed and NV2A pairs share the existing 32-pair bound. Normal/Razor checks pass 52 fixed submissions and 1,526 full frames / 1,594 RHI scenes per pool; mixed-cache checks retain native GPU pairs and match owned CPU overflow exactly. Memory restores after every context. Additional NV2A domains, production budgets and real-game GXM integration remain open; the game's `--renderer gxm` option (spec M17) has no backend yet. See [fixed vertex qualification](docs/superpowers/notes/2026-10-11-m16-gxm-fixed-vertices.md).

Owned NV2A draws now ignore inherited fixed-function lighting, texgen and texture-matrix flags during GXM pixel admission. Normal/Razor device probes with poisoned inactive uniforms retain exact native/CPU parity (145 ordinary and 24 point cases per pool). This fixes a live-census rejection; the subsequent pre-transformed mapping is described below, and real-game qualification remains open. See the [post-census admission evidence](docs/superpowers/notes/2026-10-11-m16-rhi-census.md).

Pre-transformed vertices now select UV0/UV1 through GXM vertex-fetch offsets. Missing compact UV1 uses the existing immutable default stream; full stages two/three retain their coordinates. Eight static fetch variants add 2,080 shader bytes, with no vertex rewrite or per-draw uniforms. Normal/Razor full device checks pass 60 new pixel cases and 1,588 frames per pool within the existing budgets. The live census now has no structural admission errors; production texture capacity and live GPU parity remain open. See [coordinate mapping and hardware evidence](docs/superpowers/notes/2026-10-11-m16-gxm-pretransformed-vertices.md).

Fixed/native GXM pairs now share one registration per immutable vertex GXP. The pair bound stays 32; `GXM native vertex admission` also reports `registered vertex sources`. Focused device checks reduce 32 fixed registrations to one and vertex USSE from 45,312 to 41,472 bytes while preserving pixels and teardown. See [resource sharing and qualification](docs/superpowers/notes/2026-10-11-m16-gxm-shared-sources.md).

The private census now reports `vertex_pair_model`, using the backend's exact source/fetch/blend/fragment selectors and explicit complete-bank assumptions. Native and hybrid observers agree on 24 lifetime pairs / 20 peak pairs in the measured early-garage route, within the existing 32-pair limit. This models capacity; live shader output and production texture memory still need qualification. See [pair capacity and model limits](docs/superpowers/notes/2026-10-11-m16-gxm-pair-capacity.md).

The diagnostic factory shares an explicit immutable texture budget between its planner and mapped CDRAM backing; `GXM texture budget` logs the limits. With the smaller generated-code candidate, contiguous depth/vertex-ring/shader storage lets a native-footprint startup model hold the full 8 MiB main-RAM reserve and render 230 images on normal/Razor builds. Compiler defaults remain unchanged pending performance checks, and game GXM stays gated on complete-host/live-bank qualification. The default texture budget remains 4 MiB / 128. See [texture backing](docs/superpowers/notes/2026-10-11-m16-gxm-texture-budget.md), [shader storage](docs/superpowers/notes/2026-10-11-m16-gxm-usse-memory.md) and [depth/ring memory qualification](docs/superpowers/notes/2026-10-11-m16-gxm-depth-memory.md).

GXM preserves viewport transforms larger than an attachment and clips through the scene and color surface. Normal/Razor device suites pass 1,590 frames / 1,658 scenes per geometry pool, including oversized and offset viewport checks without additional CPU image traffic. This fixes a rejection in the private native game run; whole-game images, runtime memory and performance remain unqualified. See [viewport qualification](docs/superpowers/notes/2026-10-11-m16-gxm-viewport.md).

Actual private GXM now renders 2,998 opening frames with 55,658 programmable GPU draws and 40,144 numeric CPU fallbacks. Matching Razor captures identify vertex admission and CPU lowering as hot paths. NEON admission and packed-byte extrema reduce a captured-binding device benchmark by 11.0–11.1%, retaining exact scalar decisions, reasons and owned bytes. This measures local admission cost; whole-game speed and parity qualification remain open. See [CPU profile and optimization evidence](docs/superpowers/notes/2026-10-11-m16-gxm-admission-performance.md).

GXM CPU fallbacks now write final packets directly from batch results and initialize input scratch once per draw. This removes the intermediate 116-byte record per vertex and its index copy. A captured AOT fallback benchmark improves 15.4–15.5% with identical packets, including compact/full layouts; hardware pixel and point checks remain exact. These local gains are separate measurements and do not add into a game FPS claim. See [fallback measurements](docs/superpowers/notes/2026-10-11-m16-gxm-admission-performance.md#direct-owned-cpu-fallback).

Regenerate the fixed GXM bank with `gxm_shaders.ps1` for the full fragment's qualified O2 profile; stale O1 full fragments now reject. All precision guards and other programs' O1 profiles remain. The unchanged shader completes a local device workload 6.4% faster with exact fixture pixels; normal/Razor full RHI suites pass with exact memory restoration. This is separate from game FPS. See [fragment measurements](docs/superpowers/notes/2026-10-11-m16-gxm-admission-performance.md#strict-full-fragment-compilation).

For a separate renderer requirements run, add `--renderer null --rhi-census <private-report.json>` to either host. It records exact raw NV2A identities, layouts, material/pipeline/sampler combinations, numeric fallback counts and modeled native texture residency while preserving a bounded set of queued frames. The report covers the executed prefix; inspect its completeness/model flags and frame range. It contains game shader words: keep it outside the repository and never commit or distribute it. This observer suppresses FPS lines and does not qualify GPU execution. The M17 native GXM renderer's sizing figures are in the same report: per frame, the bytes a frame slot would hold (`slot_model`: vertex and index runs, NV2A constant blocks, generated line indices, fixed-function and fragment uniform blocks, each rounded to 64 bytes and every block counted as if nothing were reused, plus the 16-byte guard), the NV2A constant blocks a repeated constant generation would reuse, the scenes per target size and the live target surfaces (`scenes_per_target_size`, `target_sizes`), and the state-change mix between consecutive draws (`change_mix`: program, texture, blend, depth and uniform buffer changes). The full M17 model (`full_model`, `texture_arena`, `patched_families`) replaces S9's upper bounds with the real portable code: fragment blocks sized by the key's `fragment_layout`, the uniform planner's reuse reported apart (`uniform_reuse`: blocks, hits and bytes per kind, with the slot size once reused blocks are left out), the swizzled texture arena (`texture_arena`: sampled textures in the M17-D7 layout, 64-byte granules, a revision or destroyed texture held until three frames after its last read) and the bank and patched-object counts that `KeyDeriver` derives (`patched_families`, including the keys only `--gxm-gles2-compat` adds). `--rhi-census-windows <first>-<last>[,<first>-<last>...]` (inclusive frame numbers from 1, at most 64 ranges, only with `--rhi-census`) repeats the mix, the peaks and the full-model slot peak and reuse for each range under `windows`, for example `--rhi-census-windows 121-1111,1171-1441,1531-1621,1681-2941`. Counts only; no game data beyond the shader words the report already holds. The measured title/early-garage route uses 18 raw programs and peaks near 19 MiB / 230 native images, beyond the diagnostic texture pool. See the [census contract and production requirements](docs/superpowers/notes/2026-10-11-m16-rhi-census.md).

Actual captured game bindings now pass normal/Razor GXM color-pixel checks with GPU admission and required CPU fallbacks. The live shaders exhaust the former 64 KiB vertex-code pool; its 128 KiB replacement and simultaneous shader/texture/headroom checks pass. A private real-game GXM opening run also matches the reference guest records; full game vertex/material and performance qualification remains open. See [live-bank evidence and limits](docs/superpowers/notes/2026-10-11-m16-gxm-live-bank.md).

Generate a private offline vertex bank with the current host emitter (WSL):

```bash
bash scripts/gxm_vertex_tool.sh build/gxm-tools
python3 tools/gxm/vertex_bank.py sources --tool build/gxm-tools/gxm_vertex_generator --xbe "<your default.xbe>" --directory build/gxm-vertices
```

In PowerShell, compile those generated sources with the installed SDK:

```powershell
./scripts/gxm_vertex_shaders.ps1 -Compiler "<installed psp2cgc.exe>" -Directory build/gxm-vertices
```

Set `JSRF_GXM_VERTEX_DIR="$PWD/build/gxm-vertices"` alongside `JSRF_GXM_SHADER_DIR` when running `scripts/vita_build.sh`. Every embedding verifies the exact word/source/GXP/SDB digests, strict compiler profile and current emitter, then regenerates each Cg source from its words before accepting it. The host emitter and unchanged compiled pairs are cached for faster rebuilds. Direct CMake cross builds also require `JSRF_GXM_VERTEX_TOOL` pointing to the current host tool. The diagnostic factory uses this static bank by default; an explicit empty bank selects CPU reference. An unset directory preserves the empty-bank build. Generated words, sources, GXPs, SDBs and packages are private game-derived data: never commit or distribute them. Supplying a bank does not enable the game GXM renderer or establish complete NV2A coverage.

The native GXM diagnostic can also embed offline material-specific combiner programs. Build `gxm_combiner_generator` through `scripts/build.ps1`, supply a directory of complete 168-byte little-endian structural `.key` files, and run:

```powershell
python tools/gxm/combiner_bank.py sources --directory <private-output> --keys <private-key-directory> --tool build/win-x64-debug/libs/rhi/gxm_combiner_generator.exe
powershell.exe -NoProfile -File scripts/gxm_combiner_shaders.ps1 -Compiler <psp2cgc.exe> -Directory <private-output> -Tool <absolute-host-generator.exe>
```

Set `JSRF_GXM_COMBINER_DIR` beside the fixed shader directory for `scripts/vita_build.sh`; direct CMake cross builds also need `JSRF_GXM_COMBINER_TOOL`. An unset directory retains the generic combiner. Embedding verifies the exact 42-word key, current Cg emitter, strict fragment profile and matching GXP/SDB digests. Numeric constants and sampling values remain current-draw uniforms. The bounded material cache reports specialized/generic draws, bank misses and budget fallbacks; it never evicts submitted programs. `gxm_combiner_fixture_keys` writes synthetic smoke keys for device validation. Generated keys, Cg, GXPs, SDBs and packages stay private and uncommitted. This bank supports the diagnostic RHI; game-renderer selection and production performance remain unqualified. [Device evidence and limits](docs/superpowers/notes/2026-10-10-m16-gxm-materials.md).

**The M17 offline shader bank (`tools/gxmbank/`, spec M17-D10, D11).** The native GXM renderer compiles nothing on the device: every program comes from one bank file that `tools/gxmbank/gxmbank.py` builds on the PC from keys the PC collected. The builder needs the PSP2 SDK on Windows (`psp2cgc` of SDK 3.5.0 build 13276 is the only compiler it accepts: it checks the SHA-256 and refuses any other; `psp2cgnm` and `psp2shaderperf` are taken from the same folder) and the `gxm_emit_tool` target of the build that will load the bank. The tool is built with the Cg emitters themselves, so the bank header's identity (the emitter digest, the format, `fast_vertex_lowering` and the Cg options mask) is the one that build checks, and a bank built by an older emitter or another lowering setting is refused at start. Collect keys first with `--renderer null --gxm-identities <folder>` (above), then:

```powershell
python tools/gxmbank/gxmbank.py build --work <work> --identities <ids-run>... --xbe "<your default.xbe>" --bank <bank.bin> `
    --emit-tool build/win-x64-debug/libs/rhi/gxm_emit_tool.exe --psp2cgc "<PSP2 SDK>/host_tools/bin/psp2cgc.exe" --jobs 8
```

`build` runs, in order, `collect` (the identity folders, the device's miss files given with `--misses`, every NV2A program of the XBE in both vertex lowerings when the build has `JSRF_FAST_VERTEX_LOWERING`, each with its point variant, the strict twin of every bounded key, and the five repository programs), `emit` (each key's Cg from the current emitters), `compile` (`-O3` for fixed-function and synthetic programs, `-O1 -bestprecision -fastmath` for a fixed-function program's GLES2-arithmetic twin and `-O1 -bestprecision -nofastmath` for an NV2A program's, the keys that `--gxm-gles2-compat` draws with, compiled as vitaGL compiles `fixed.vert.glsl` and the NV2A pairs so that their positions and depths are GLES2's bit for bit; the identity files carry the twins of the keys a run drew, and `verify` records rather than checks the twins' cost (spec M17-D1; bank format 4); combiners, stages and bounded NV2A vertex programs at `-O3 -nofastmath`; strict NV2A vertex programs with `-nofastmath` at `--strict-level`, default 3; a level that fails falls back one level at a time and the manifest records it), `verify`, `pack` and `check`; each step is also a command of its own and resumes from the work folder. `verify` checks each GXP and the options in its SDB, reflects it with `psp2cgnm` against the CPU layout (BUFFER offsets, NV2A constant order, attribute set, default uniforms), requires the TEXCOORD outputs of a vertex program to be one range from TEXCOORD0, and runs `psp2shaderperf`: combiner, stage, fixed-function, synthetic and bounded programs must be in parallel mode with no branch and no `lda` while their SA registers fit in 128; strict NV2A programs are recorded (`psp2shaderperf` does not finish on them within `--perf-timeout`, 60 s, so their entry says so and carries a count of branching constructs in the Cg instead). The bounded NV2A Cg is branch-free for every input (the window tail's `nv_window_w`, the arithmetic helpers and the EXP, LOG and LIT helpers are written with selects, spec M17-D9; the strict Cg is unchanged), so `verify` passes the whole bounded family without options; `--accept-bounded-branches` remains as an escape hatch that records, instead of failing, branches in a bounded vertex program. A build with `JSRF_FAST_VERTEX_LOWERING` accepts identity folders collected with it off (their keys are strict or non-vertex programs, valid in its bank, and the XBE scan adds the bounded lowering of every program); a build without it refuses folders collected with it on. `pack` writes the bank (`bank_format.h`'s layout) and `<bank>.manifest.json` with each program's optimization level, options, cycle estimate and notes; `check` reads it back, compares it with the manifest and opens it with the C++ `BankView`; `report` prints entries, levels, cycle percentiles and bytes per family. Identity folders, the XBE, the work folder and the bank hold data derived from the game: the builder refuses every one of them inside the repository (AGENTS rule 3). `ctest -R gxmbank` runs its tests on synthetic keys (`gxm_emit_tool --synthetic-keys`); set `JSRF_PSP2CGC` to include the real compiler.

**Running the native GXM renderer (spec M17).** Copy the bank to `ux0:data/jsrf/gxm-bank.bin` (or name it with `--gxm-bank <path>`) and start `jsrf-native` with `--renderer gxm` (add `--gxm-strict-bank` for every qualification run). The renderer reads the bank and checks its header against the emitters of this build, each program with `sceGxmProgramCheck` and the five repository programs before it initializes libgxm, so a refused bank leaves libgxm untouched and the start fails with `rhi: GXM bank <path> refused: <both values>` (a bank that cannot be opened says `cannot open the file`); once gxm is the default a refused bank will fall back to `gles2` instead. Nothing is compiled on the device: a draw whose fragment program is missing from the bank draws magenta, a bounded NV2A vertex program with no bank entry draws with the strict program for the same bindings, a missing vertex program fails the frame, and under `--gxm-strict-bank` (and in every `--deterministic` run) any of them fails the run. Every missed key is appended once to the miss file (`--gxm-miss-file`, default `ux0:data/jsrf/gxm-misses.txt`), one `vertex <hex>` or `fragment <hex>` line per key, the key's canonical encoding (the bytes the bank and the identity files hold); it is game-derived data and stays outside the repository. Pull the file to the PC (outside the repository) and give it to the bank builder with `--misses <file>`, which adds every missed key to the next bank; a bounded NV2A key needs a build with `JSRF_FAST_VERTEX_LOWERING`, like an identity collected with it on. The boot logs one line per GPU pool, `gxm memory: <pool> <kind> <mapping> <bytes>`, then `gxm memory: free user <n>, cdram <n>, contiguous <n>`, and `gxm patcher (boot): buffer <a>/<size>, vertex usse <a>/<size>, fragment usse <a>/<size>, host <a>` (the same line with `(exit)` at the end of the run); these replace the `Vita renderer: leaving <n> bytes free user RAM outside vitaGL pools` line, which only `--renderer gles2` logs. At the end of the run the host logs `memory: heap arena <n>, in use <n>, free user <n>, cdram <n>, contiguous <n>`. The renderer reports, every 600 frames and at exit: `GXM bank: misses <n> (strict fallback <a>, magenta <b>)`, `GXM slots: overflows <n>, split draws <n>, peak bytes <n>`, `GXM targets: scenes-per-frame overflows <n>`, `GXM patcher: failures <n>, vertex programs <n>, fragment programs <n>`, `GXM uniforms: reused <n> of <m>`, `GXM opaque alpha: <n> draws without fragment discard`, `GXM frame arenas: runs drawn in place <n>, runs copied <n>` (spec M17-D5a: on the Vita the vertex and index runs are drawn where the recording's frame arena holds them; a run is copied into the 2 MiB frame slots only from a frame that outgrew its arena) and one `GXM time <scope>: <microseconds> us over <count>` per time scope (the scopes are `execute`, `validation and texture commands`, `keys and plans`, `scenes and draws` and `present`; each draw's program keys are derived inside `scenes and draws`, after its vertex run is placed). A 16-bit index must be below 64,000 (VitaSDK `psp2/gxm.h`): a non-indexed draw of more vertices is split, and an indexed draw that names a larger index fails the frame. `--probe-frames` copies the back buffer with the 2D engine after the frame's last pass and waits for the copy before the present, so a probe frame costs a wait (probes are off the timing path); `--probe-dir` saves the images as on the other renderers.

After staging the game and `new_game.txt`, launch a fresh warm production trial through host0:

```powershell
powershell.exe -NoProfile -File scripts/vita_trial.ps1 -Self build/vita/host_native/jsrf.self -Elf build/vita/host_native/jsrf-native -Snapshot <warm-userdata-folder> -OutputDirectory <new-folder-outside-repo> -Name trial -RunSeconds 40
python tools/frame_windows.py <baseline-log> <trial-folder>/game.log --phase title:2251:2341 --output <new-report.json>
```

The trial script freezes the SELF, ELF, adjacent symbols and `sce_sys` app metadata, copies fresh userdata, records digests and separate staging/run times, and fetches the log directly through TMServer. It requires Windows PowerShell 5 and an idle device; it preserves memory mode, clocks and serving root. Use 40 game seconds for title, 50 for early garage (`--phase garage:2851:2941`), or 60 for the full opening route. Add `-GpuVertices` for the explicit experimental GPU vertex path; the recorded trial metadata includes that choice. Build the next candidate while the frozen one runs. Timings include audio but exclude hashes, probes, WAV output and Razor observers; full correctness and milestone acceptance checks remain separate.

For focused Windows checks, `scripts/build.ps1 -Preset win-x64-debug -Target jsrf_tests -TestRegex '^unit$'` builds only the selected target and runs matching ctests. `-NoTest` still supports running individual doctest cases afterward. Omit `-Target` and `-TestRegex` for the normal full build/suite; each preset still needs its own PowerShell process.

The earlier grouped intermediate-range proof is retained only for explicit diagnostics/reference tests. It no longer gates GLES2 NV2A draws or runs while creating their snapshots. Exceptional arithmetic now needs GPU helper and actual-game validation; historical proof/fallback measurements remain documented as historical evidence. [GPU-only implementation plan](docs/superpowers/plans/2026-10-14-m16-gpu-only-vertices.md).

An experimental portable native vertex path (M16-D6) compiles decoded NV2A programs into C++ kernels. Build `native_vertex_generator` through `scripts/build.ps1 -Preset win-x64-debug -NoTest -Target native_vertex_generator`, then run `build/win-x64-debug/libs/xshader/native_vertex_generator.exe <your-default.xbe> <private-build-folder>/native_vertex_kernels.cpp`. The output contains your game microcode and must never be committed or distributed. On Windows, pass its absolute path as `-NativeVertexSource` to `scripts/build.ps1`; on Vita, `scripts/vita_build.sh` uses `$JSRF_RECOMP_DIR/../native_vertex_kernels.cpp` when that file exists, or set `JSRF_NATIVE_VERTEX_SOURCE` to its WSL path (an explicit empty value turns the kernels off). Other CMake builds accept the same `JSRF_NATIVE_VERTEX_SOURCE` file option. Keep that option empty for the existing CPU batch path. Binding requires full microcode equality; unsupported or unmatched programs retain that fallback. [Native NV2A coverage and device results](docs/superpowers/notes/2026-10-10-m16-native-nv2a.md) distinguish CPU kernels from the planned RHI GPU path. This option does not enable GPU vertex execution or establish full game performance/parity qualification.

Experimental GLES2 point draws now consume NV2A point-size output on the GPU and preserve it through owned CPU fallback. Fixed point packets require nine GL attribute locations. Vita checks pass indexed point pixels, forced CPU fallback and invalid-size rejection. Larger/fractional sizes and actual-game point usage remain unqualified. [Point coverage and limits](docs/superpowers/notes/2026-10-11-m16-gles2-points.md).

GLES2 GPU-pair lookup reuses owned immutable shader snapshots before comparing generated source, retaining exact source/layout/pixel keys and the 32-pair limit. A Vita benchmark over captured game bindings reduces lookup cost by 64.18%; this is a local CPU result, not a game FPS gain. [Cache measurements and actual JSRF validation](docs/superpowers/notes/2026-10-11-m16-gles2-cache-performance.md).

Vertex admission checks fetched float32 source endpoints directly while preserving temporary checks and operation rounding. The captured-binding Vita benchmark reduces aggregate admission cost by 8.17%, with identical decisions and fallback reasons. Whole-game speed qualification remains open. [Admission measurements](docs/superpowers/notes/2026-10-11-m16-vertex-source-admission.md).

Vertex admission retains definite SLT/SGE results when operand ranges prove the comparison. Subnormal endpoints keep both outcomes for flush-to-zero safety. This prevents unnecessary reciprocal fallbacks without changing shader arithmetic or numeric limits; the two large captured RSQ draws still require CPU fallback under grouped admission. [Diagnosis and qualification](docs/superpowers/notes/2026-10-11-m16-native-admission-experiments.md).

The experimental VitaGL GPU vertex path now qualifies RCC ranges spanning zero through the NV2A finite signed clamp. A captured-binding device replay confirms 25 GPU draws and four CPU fallbacks with exact CPU-reference pixels; the previous check admitted 17. JSRF's opening profiling run moves 15,342 draws from CPU fallback to GPU execution, with unchanged guest arena peaks. RCP/RSQ, exceptional bindings, point-size and later-overflow guards remain. The late-title slowdown persists; a whole-game FPS gain is unqualified. [RCC hardware evidence and trace limits](docs/superpowers/notes/2026-10-11-m16-rcc-gpu-admission.md).

Private Vita scheduling experiments use application cores 0-2: renderer on 1,
worker on 0 and guest callbacks on 2. Isolated tests reduce owned fallback cost
by 45.4%, parallel admission cost by 39.9%, and qualified wide-first admission
scan cost by 14.0%; these are separate comparisons, not additive FPS gains.
Actual JSRF confirms core residence, but late-title slowdown persists and CPU
trace loss limits timing comparisons. Production scheduling is unchanged.
[Worker measurements and trace qualification](docs/superpowers/notes/2026-10-11-m16-native-workers.md).

ARM32 vertex admission now keeps its bounds comparisons in NEON under strict
floating-point compilation. Hardware checks preserve exact bounds and all 29
captured pixel comparisons; the isolated bounds scan is 60.4% faster.
This does not establish a whole-game FPS gain. See the worker note above for
the matching JSRF traces, capture errors and separate component measurements.

The common packed opaque-alpha certificate scan is29.1% faster in a paired
Vita benchmark with26321 exact decisions. Its actual JSRF PC share falls
8.17% to6.60%, with unchanged draw counts; garage FPS remains about15.
Separate matching CPU/SGX captures are retained. [Scan evidence and
limits](docs/superpowers/notes/2026-10-12-m16-opaque-scan.md).

ARM dword stores bypass the optional tracking call when no hook is installed,
with the tracked body kept in a separate helper. A Vita probe preserves all
36 behavior cases and reduces local store cost by 24.4%; actual JSRF text
grows by 318 bytes. Matching CPU/SGX captures show unchanged draw and guest
memory counts, but garage FPS remains about 15. [Store measurements and
limits](docs/superpowers/notes/2026-10-12-m16-outlined-stores.md).

Forward, untracked REP fills of repeated bytes now use the native memory-fill
routine; other fills retain the original element loop and callback order.
The device probe saves 95.9% on zero-fill work, while the actual garage still
runs around 15 FPS. [Fill measurements and validation limits](docs/superpowers/notes/2026-10-12-m16-rep-fills.md).

Experimental GPU admission can now prove rejected draws of 5-32 vertices in
bounded four-vertex parts. Captured coverage rises from 25 to 26 GPU draws;
the newly admitted draw matches CPU pixels exactly. The local admission plus
fallback benchmark is about 2.6% slower, so this is a coverage extension with
production performance qualification still open.
[Small-draw proof, measurements and JSRF traces](docs/superpowers/notes/2026-10-11-m16-small-draw-coverage.md).

Experimental GPU vertex recording compacts unused gaps in indexed NV2A streams,
preserving exact vertex bytes and primitive order. The reusable helper reduces
captured-draw Vita copy/remap/admission/fallback cost by 25.06%, with exact
pixels on all29 captured draws. Actual JSRF completes the route with unchanged
draw/guest-memory counts; garage FPS is essentially unchanged. Whole-game
performance qualification remains open. [Indexed recording
evidence and limits](docs/superpowers/notes/2026-10-12-m16-indexed-vertices.md).

The draw recorder now recognizes all ten NV097 primitive types. Line loops
close through indexed line strips, quad strips retain paired winding, and
convex polygons use triangle fans. The three new conversions require smooth
shading; quad strips and polygons also require solid front/back fill. Other
raster states are skipped with a warning and a `state` counter. Actual Vita
pixels match explicit reference topology; full NV2A raster-state coverage
remains open. [Primitive qualification](docs/superpowers/notes/2026-10-12-m16-primitive-coverage.md).

For devkit profiling, build an optimized Razor package separately:

Traces176/177 restore the missing native job records after idle-devkit reboots:
Razor's native correlator accepts both, including177's fragment/draw group45.
Earlier traces171/173 still fail correlation and CSV175 remains empty. Trace177
has independently checked sampled vertex/fragment activity timing, retained with
its timeline/CSV in Desktop/jsrf-razor. Trial180 also passes native correlation:
its 509.66 ms sample contains97.48 ms vertex and192.42 ms fragment any-core activity.
It imports19 offline O3 vertex shaders and2 explicit O1 fallbacks through VitaGL;
runtime compilation remains O1 after the runtime O3 trials exhausted the existing
startup heap budget. Actual180 completes, but late gameplay remains5–6FPS;
rendered-pixel equivalence and a paired gain are unqualified. Individual draw timing, Razor's GUI views
and replay need separate qualification. See the
[current correlation diagnostics](docs/superpowers/notes/2026-10-13-m16-vitagl-only.md#gpu-timing-correlation-diagnostics).

Use the actual `jsrf-native` game with `--renderer gles2` (VitaGL) as the Vita iteration and optimization baseline. The public Vita CLI and trial script already select it. Profiling uses vitaGL's built-in hooks; the GLES2 RHI does not interpose on GXM. Take CPU and GPU captures in separate game runs because HUD GPU tracing occupies PerfMon. Renderer optimization focuses on batching, GL state/upload work and vitaGL's provided APIs and flags; native GXM work is deferred.

Build the profiling archives with `bash scripts/build_vitagl.sh <out-dir> razor-gpu`
(`HAVE_DEVKIT=1 HAVE_RAZOR=1`) for GPU profiling, and `razor-cpu` (which adds
`HAVE_CPU_TRACER=1`, frame synchronization at buffer swaps) for the separate CPU
archive. Use the selected archive explicitly; the build checks that its profiling
imports match the requested CPU/GPU mode.

For the visible GPU HUD on the devkit, generate a GPU-only configuration:

```powershell
powershell.exe -NoProfile -File scripts/razor_hud_settings.ps1 -OutputFile <new-settings-file>
```

Stage it as `host0:hud_settings.ini` in the target's file-serving directory
before starting JSRF. It enables the native Razor HUD and its GPU display,
disables the CPU HUD and TRACE/LIVE modes, and preserves an existing output
file. The four HUD cores are GPU cores. The HUD shows vertex/fragment job
timelines and buffer usage; it adds its own graphics work, so use a separate
run for optimization comparisons. Preserve each run's settings and matching
symbols. A loaded HUD module alone does not verify visible timing lanes.

Runtime-compiled shaders also need matching `.sdb` source associations for
Razor's Cg view. vitaShaRK's [association support](https://github.com/Rinnegatamante/vitaShaRK/commit/df24065e65098b2d1ac533760109ad4367573f28)
provides the public `shark_set_shader_association_path` option. The installed
parent library lacks it. The isolated profiling candidate selects the new
library/header together, configures an existing short host0 output directory
before VitaGL initialization, and uses a separate cache keyed to the compiler
archive and association mode. Existing cached binaries bypass this compiler
output and cannot supply associations retroactively.

Keep the generated `shader-associations` folder with that capture's own shader
binaries and SELF/ELF. In Razor, use **Update Cg Association** and add the real
host folder to its search directories. Matching application shader IDs and
source are checked separately from replay resources and GPU timing. Captured
HUD or other precompiled shaders may lack source associations.
Use the trace configuration below in a separate run for PMON draw analysis.

Set `JSRF_VITA_RAZOR_SCOPES=OFF` for a marker-free CPU sampling control.
It removes automatic operation push/pop markers while keeping PERF setup,
vitaGL frame synchronization, raw CPU capture and matching symbols. The default
is ON; detailed markers are useful for phase analysis but affect performance.

```bash
JSRF_VITA_RAZOR=ON JSRF_VITAGL_LIBRARY="<razor-cpu out-dir>/libvitaGL.a" JSRF_RECOMP_DIR="/mnt/c/<repo>/build/win-x64-debug/recomp" bash scripts/vita_build.sh
# Separate GPU archive, without HAVE_CPU_TRACER:
JSRF_VITA_RAZOR=ON JSRF_VITA_RAZOR_GPU_TRACE=ON JSRF_VITAGL_LIBRARY="<razor-gpu out-dir>/libvitaGL.a" JSRF_RECOMP_DIR="/mnt/c/<repo>/build/win-x64-debug/recomp" bash scripts/vita_build.sh
```

This writes `build/vita-razor/jsrf_razor.vpk` and `host_native/jsrf_razor.self`; keep the matching original `host_native/jsrf-native` ELF for source debugging. Extract the VPK outside the repository and launch its full `eboot.bin` path with `psp2run /device:host0 /elf <path>`. Trigger SGX captures through Razor using the driver-provided capture hooks. Preserve each SGX before another capture; it contains game imagery. Production uses the default Razor-OFF build.

For automated SGX collection, set `JSRF_RAZOR_GPU_CAPTURE_FRAME=N` in a GPU-only
Razor build. Zero disables the request. After N successful host renders, the
host asks Razor to capture the next actual frame to `host0:jsrf-razor-gpu.sgx`;
the run must continue beyond N. The log records a request, not completion.
VitaGL owns all capture modules, heartbeats and display synchronization.

For GPU hardware timings, also set `JSRF_VITA_RAZOR_GPU_TRACE=ON` when building.
The selected vitaGL archive loads Razor HUD/capture and owns display
heartbeats. The RHI disables automatic CPU scopes and CPU PERF initialization
for this mode; the GPU archive must omit CPU frame synchronization. Collect CPU
captures in a separate build with this option OFF. An SGX capture alone has
no per-draw timings.
Generate a new configuration with Windows PowerShell:

```powershell
powershell.exe -NoProfile -File scripts/razor_gpu_trace_settings.ps1 -MetricsGroup 45 -Rate high -Size high -StopFrame 2400 -TraceName jsrf-fragment-draws -OutputFile <new-settings-file>
```

With the devkit idle, reboot it through Target Manager before this GPU trace
workflow. This restored missing job records in actual JSRF trace176; the exact
cause of the earlier device state remains unknown. Preserve the existing
`host0:hud_settings.ini`, then stage the generated file there before launching
JSRF. The generator disables CPU HUD and selects TRACE last. Group45 selects
fragment/draw metrics; group43 selects vertex/draw metrics. Group0 is the
overview group and also passed the required vertex/fragment metric check in
trace176. A selected group alone does not prove usable correlation: verify
Vertex and Fragment Processing Job Active in the resulting PMON. The accepted
group45 traces177/180/184 provide sampled activity; complete individual draw
durations remain unqualified. New traces use high1M sampling and the high96MB
buffer, following the user's profiling policy. The older accepted traces used
different settings and remain historical evidence. Sampling controls timing
granularity; buffer size alone does not prove complete-frame coverage. Later
high/high189/192 fail native complete-frame correlation. Early-phase205 keeps
frozen184/group45/high/high and stops the HUD trace at240; native correlation
passes with five complete frames. Its152.908ms timing window is an early-phase
sample, not the later slow scene. Host frame identity, GUI/replay and individual
draw timing remain unverified. Own raw PMON, symbols, associations and native
qualification are in `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v205-20261014`.
The207 package retains fresh maximum-buffer PC/PFT captures with its own symbols.
Its native PC export contains92.48% unresolved low addresses despite verified
SELF/runtime identity; PC-first does not prevent the symptom. No guessed address
correction or known-sample-only ranking is applied. PFT retains partial timed
records and its dropped-graph/frequency diagnostics. These limitations accompany
the raw files under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v207-20261014`.
The newer214 maximum-buffer CPU trace captures the dense577–579-draw scene with
public stage markers and matching SELF/ELF. Five complete frame scopes measure
admission78.599ms, CPU fallback26.391ms and uploads21.644ms per frame, inside
185.700ms execution. Instrumentation overhead remains; nested scopes are not
additive and these are not production FPS. Its raw trace, native export and
per-frame analysis are under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v214-20261014`.
The earlier-input route shortens diagnostic runs to120seconds; its changed input
timing excludes FPS comparisons with the older route. GPU205's separate212
analysis extracts five measured native boundary periods,8.556–42.798ms, while
individual draw timing and dense CPU214 pairing remain unverified. See
`Desktop/jsrf-razor/JSRF-Razor-GPU205-frame-times-v212-20261014`.
Retain the resulting `.pmon`, matching SELF/ELF,
settings and SGX under the run's `Desktop/jsrf-razor` folder, then restore the
prior HUD settings. In Razor, open the PMON and select GPU Trace Summary,
Frame Info, Draws Overview to inspect and sort sampled draw durations. These
hardware-block durations can overlap; they are not CPU GL-call durations or
exclusive whole-draw costs. Complete frame/job/draw correlation must be checked
before interpreting them. Disable the GPU trace build option for CPU captures;
the two profiling workflows use PerfMon separately.

The latest offline fragment trial184 passes native correlation with all ten
required global/per-core metric lookups. Its509.66ms sample contains91.56ms of
vertex activity and128.43ms of fragment activity. These are sampled episodes;
complete per-draw timings, GUI replay and pixel equivalence remain unverified.
The actual JSRF route completed and its final uncaptured windows logged8.5–8.6FPS,
an unpaired observation. Matching SELF/ELF, PMON, SGX, timing report and timeline
are in `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v184-20261014`.
See [offline fragment evidence](docs/superpowers/notes/2026-10-14-m16-offline-fragments.md).

CPU185 profiles those same shader payloads in actual JSRF. Its separate PC
capture retains382,471 samples; its PFT retains7,911 named timed records for
function calls in Razor's timeline. PFT also reports a frequency warning and
dropped callgraphs, so it is partial coverage. The package with its own symbols
is `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v185-20261014`.
See [CPU coverage and recovery limits](docs/superpowers/notes/2026-10-14-m16-current-shaders-cpu185.md).

CPU186 tests a private native byte-sort leaf in actual JSRF. Its323 startup
comparisons pass, with7.790% synthetic Cortex-A9 saving; no FPS gain is attributed.
Four CPU captures with matching symbols are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v186-20261014`. The shorter late
PFT retains4,395 named records with incomplete callgraphs.
See [native sorting evidence and capture limits](docs/superpowers/notes/2026-10-14-m16-native-buckets-cpu186.md).

CPU captures now default to the maximum buffer. The installed CPU CLI exposes
no adjustable sampling rate; PFT captures hardware program flow. GPU traces use
high rate/high size (1M samples/second,96MB). Preserve transfer stalls and dropped
records when assessing coverage.

Current optimization focuses on the game thread. Actual299's raw CPU capture,
matching SELF/ELF and game-region report are under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v299-20261015`.
Read `animation-partition.md` for the contained root/walker/handler split:
88.044ms scheduled CPU in traversal outside handlers,1.244ms in handlers.
These diagnostic costs include instrumentation and are not a speedup. Four-byte
aligned labels fix the corrupted names observed in298. The earlier296 PFT
loses most game-thread graphs, and its per-thread loss report preserves that
limitation. See [game-thread measurement](docs/superpowers/notes/2026-10-15-m16-game-thread-costs.md).
The same folder root also retains301 and301-repeat CPU captures with matching
symbols: typed matrix/helper fusion lowers local animation-root CPU4.797% and
5.032% in independent diagnostic windows. The current source wires the native
walker after validating its original entry and eight selected helper mappings;
partial/none replacement selections keep their requested behavior. Startup logs
`native model walker: 0x0005E9B0 with eight selected typed helpers` when enabled.
The material-record traversal also uses its four selected native matrix helpers
while retaining live resource queries and callbacks. It logs
`native material record: 0x0005C840 with four selected typed helpers` when its
original entry and helper ownership checks permit installation. The collision
gather 0x000163D0 and the attachment simulation 0x00015520 follow the same rule
(see the production build above for all four lines). Partial/none selection
retains the translation when these dependencies are unavailable.
Public integration330 completes the180second JSRF run with90,083GPUdraws and
zeroCPUvertexfallbacks. Raw CPU and matching SELF/ELF remain in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v330-20261015`.
Game-thread index recording now copies zero-base inputs directly into the frame
arena. Actual334 and its same-image repeat support6.9–8.5%lower draw-recording
CPU in the observed branch mix;245recording/native cases pass. Their raw CPU
captures and own symbols are linked by `Desktop/jsrf-razor/Current-JSRF-Captures.md`.
No whole-game FPS gain is qualified.
The302-repeat callback report attributes
469.587of479.379ms traversal CPU to virtual methods; its raw capture and symbols
are retained too. `Current-JSRF-Captures.md` in `Desktop/jsrf-razor` links them.
The narrower308/310 captures follow the material callbacks into496E0, the
largest selected method in that measured branch. Their complete nested costs,
raw captures and matching symbols remain in the same profiling folder.

With the game running, use Windows PowerShell 5 and its process ID. For named function calls and timings in Razor's timeline, capture Program Flow Trace (PFT):

```powershell
powershell.exe -NoProfile -File scripts/razor_cpu_capture.ps1 -ProcessId <decimal-pid> -RazorSelf <matching-self> -Phase garage -Mode pft -Milliseconds 50 -BufferSize max
```

Profiling packages, raw CPU/GPU traces, matching symbols, logs and reports belong under `Desktop\jsrf-razor`. The CPU script creates a unique subfolder there by default; `-OutputDirectory` can select a specific new subfolder. Preserve each game-generated SGX/PMON from the existing TMServer serving root into its run package before the next capture. Keep matching SELF/ELF files beside the traces.

CPU reports include recorded scheduler occupancy on application cores 0-2,
per-thread time on each core, thread IDs and observed priorities. Overlapping
scheduler bars are unioned and clipped to the capture. Recorded idle time,
unrecorded time and conflicting idle/active intervals are reported separately;
missing records never establish spare CPU capacity. Missing scheduler data is
reported as unavailable. These intervals do not prove affinity masks or
production utilization, and native loader errors remain visible alongside the
function timings.

PC-sample reports also summarize timed user-marker scopes when the profiling
build records them. Complete calls show mean/max wall milliseconds from
Razor's timestamp clock; partial calls are excluded. Overlaps are unioned
per scope and thread. These inclusive intervals contain waits/preemption;
they are separate from PC shares, scheduled CPU time and timed PFT functions.

Razor builds include renderer phase scopes for vertex admission, CPU fallback,
opacity scans, uploads, uniforms, submission and presentation. They compile
out of production. See [actual JSRF phase measurements](docs/superpowers/notes/2026-10-12-m16-renderer-phases.md)
for the current costs and capture limits.

The Vita native host logs `CRI unused idle counter remains dormant` and
keeps that unused statistics thread suspended. Normal CRI locks still restore
each caller's priority, and the audio server still runs. This reclaims CPU
capacity; it has not established an FPS gain. See [counter evidence](docs/superpowers/notes/2026-10-12-m16-cri-idle-counter.md).

The private two-core vertex-admission trial reduces traced renderer wall time,
but whole-game performance remains unqualified. See [admission measurements](docs/superpowers/notes/2026-10-12-m16-parallel-admission.md).
The private vitaGL scratch-memory trial also reduces upload scopes; see
[stream-buffer measurements](docs/superpowers/notes/2026-10-12-m16-vitagl-stream-buffers.md)
for its CPU/GPU evidence and remaining qualification.
Frame-arena copies construct payload bytes once while preserving zero padding
and zero-initialized allocations. See [copy-path evidence](docs/superpowers/notes/2026-10-12-m16-frame-append.md)
and [private three-core admission measurements](docs/superpowers/notes/2026-10-12-m16-three-core-admission.md)
for byte checks, device timings and actual-game profiling limits.
The bounded frame queue returns a discarded spare's recording allowance, so
completed bursts preserve the configured recording budget and permit producer
and renderer overlap. Its queue capacity and largest-arena reuse policy stay
the same. See [queue-wait evidence](docs/superpowers/notes/2026-10-12-m16-queue-recording-slots.md).
The Vita's three frame recordings are allocated once and never again
(`rhi::FrameReservation`, `host_native/vita/budget.h`): each records into an 8 MiB
memblock of its own, allocated at boot outside the heap and lent to it for the run
(spec M17-D5a: uncached for the gxm renderer, which draws the vertex and index runs
where they are, cached for GLES2; the block's last 4 KiB page is the GPU's overfetch
guard), takes 1,024 draw records when it is first acquired, and every recording the
render thread hands back or the queue drops waits in a spare list for the next
acquisition instead of being freed and replaced. Under gxm the render thread holds
each executed recording until the vertex notification of its frame's last scene
(the GPU reads its runs until then) and returns it at once otherwise; at exit the
native host logs `render: recordings parked <n> (at most <m> at once), arena fence
waits <k> (<ms> ms); the game thread waited <j> times (<ms> ms) for a recording`. A
frame that needs more than its block still records, its arena continuing in a heap
vector holding a copy of what it recorded, and is counted. A dropped frame's passes on target textures move into the next frame
only within the room that frame's arena and draw vector already have, newest
first; older passes that do not fit are discarded and counted, and texture
commands always move. The earlier design freed and reallocated arenas of
5, 6, 8 and 11 MiB between the game's own allocations, and after a long render
stall (writing a probe image to the memory card holds the render thread for about
9 s) the 64 MiB heap had no 8 MiB hole left with 27 MB free. The log's `rhi arena:`
lines (after any execute slower than 100 ms, and around `--render-stall`) show the
allocations, the largest frame, the frames over their reservation and the discards;
on the Vita a `Vita heap` line gives newlib's obtained, in-use and free bytes beside
them. See the [fragmentation note](docs/superpowers/notes/2026-10-17-arena-fragmentation.md).
CPU reports also show [recorded scheduler overlap within complete scopes](docs/superpowers/notes/2026-10-12-m16-marker-scheduled-overlap.md),
with missing coverage marked unknown. This separates recorded activity from
wall intervals without inventing per-thread PC or exclusive function costs.

PFT defaults to a 50 ms request and maximum buffer. Busy loops and memory operations can fill the trace buffer; maximum-buffer transfers can also stall execution, so retain transfer diagnostics and check the unchanged watchdog. The native export must contain named timed game-process `FunctionRecord` entries, not just a named `Function` table. The report converts clock ticks with the exported timestamp clock rate, separates unresolved timed records, and lists function costs separately for each native thread ID. Threads with the same name remain separate. Process totals do not establish game-thread costs, and inclusive parent and child times overlap. The report preserves Razor warnings and native loader errors (including dropped callgraphs that have no SQLite warning row). A frequency-change or overflow warning can indicate lost data even when function names are visible. PFT itself needs no compiler instrumentation; the matching symbols enable names. Application markers require the profiling build separately. The profiling build loads `SCE_SYSMODULE_PERF` before frame sync; rebuilding is required to correct the older build's stop-capture synchronization timeout. `psp2run` can exit on Razor's deliberate software breakpoint while the game continues; verify the selected process and device log before treating that as a game exit.

For statistical PC samples, use `-Mode pc-sample -Seconds 5` instead. This remains the default mode for existing commands, with the maximum buffer. Sampling supplies hit counts and scheduler CPU time; it does not provide timed function calls. Use either `-Seconds` or `-Milliseconds` for the request, up to 30 seconds, and `-BufferSize min|normal|max` to override the buffer default. The installed CPU capture CLI has no configurable sampling-rate option.

Installed Razor/TMServer tools are required; their directories can be supplied as parameters. Optional `-Demangler <arm-vita-eabi-c++filt.exe>` expands C++ names in the PC-sample report. The folder contains raw RZR, SQLite export, capture metadata and JSON/Markdown reports. Use the matching `jsrf_razor.self` or a byte-identical `.self` copy of the loaded `eboot.bin`. The symbol packer preserves the module identity and original symbol slots so Razor retains native function names in the capture. It also supplies bounded ARM import-stub extents and corrects the converter's stale data mapping at those entries, without changing loaded code. The script checks the loaded host0 executable digest and records TMServer's module fingerprint/segments; the PC-sample analyzer verifies them before adding fallback functions and keeps Razor's names for matching ranges. PFT analysis uses Razor's native names directly. Capture overhead is excluded from FPS claims. GPU frame captures (`.sgx`) and performance traces (`.pmon`) are different formats. Actual-game GLES2 SGX184 loads without logged missing-memory/USSE errors, and PMON184 passes all ten required native correlation lookups. Earlier failed traces remain invalid; GUI replay and complete per-draw timing remain unverified. Private GXM SGX files still have missing-USSE errors. See the [Razor evidence and limitations](docs/superpowers/notes/2026-10-10-m16-razor.md).

The native renderer stops vitaGL from taking additional user RAM once the remaining free memory is below 8 MiB. This threshold cannot restore memory already allocated: Console Size mode reports 6 MiB free immediately after the guest block. `Vita memory` lines report free user, CDRAM and contiguous memory before/after the guest block and before the renderer. The smoke app keeps its 16 MiB threshold.

Successful native exits log `portable x87: <sequence> <n> calls`, counting the decompiled math sequences and translated x87 math helpers separately. The scripted route's counts are in `docs/superpowers/notes/2026-10-09-m15-x87.md`. Both no-override and default-override device runs match all 3,597 PC reference frames.

The GLES2 renderer differs from SDL GPU in a few documented ways (bump-mapped mip selection, samplers shared between stages, no mipmaps on a texture whose chain stops before 1×1, the 4:3 present), and it works around several vitaGL departures from OpenGL ES 2.0; `docs/superpowers/notes/2026-10-07-gles2-vita-notes.md` lists them with the open problems (program caching, native resolution, pacing, the SGX's limits).

On the Vita, `xplat` maps every path without a device (`ux0:`, `app0:`, ...) under `ux0:data/jsrf/`, where the game's files will live, and turns `\` into `/`. `jsrf_smoke.exe`, the same app for the desktop, is built by the Windows presets too (`build\<preset>\apps\vita_smoke\`).

## Running

```powershell
.\build\win-x86-debug\host\jsrf.exe --xbe "D:\Games\JSRF\default.xbe"
```

| Option | Meaning | Default |
|---|---|---|
| `--xbe <path>` | The game's `default.xbe` (required, either here or in an option file) | none |
| `--options <file>` | Read one option per line before applying the command line. Paths may contain spaces; values are literal and need no shell quotes. Blank lines and lines beginning with `#` are ignored. A missing file supplies no options; an unreadable file is an error. Multiple files are read in order, and explicit single-valued options override their values. Files cannot include another `--options` file. | none |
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
| `--deterministic` | Deterministic run (spec M4b): a virtual clock, one guest thread at a time, and the CRI glue that would spin replaced. The same XBE, data, warm `Z:` cache and input then run the game identically. Needs the guest arena at 0x02000000 (the log says `arena: 128 MB at 0x02000000`) and the kernel state slot at 0x0A000000 (`kernel state slot: 1024 KB at 0x0A000000`), both in `jsrf.exe`'s own image; if either is unavailable the start is refused with exit code 1 and a `lockstep: --deterministic needs ...` line (normal mode does not need them) | off |
| `--unpaced` | With `--deterministic`: virtual time runs as fast as the host computes it (tests); `--run-for` counts virtual seconds | paced to host time |
| `--keep-every-frame` | Both hosts, with `--deterministic` (exit code 2 without it): the frame queue drops no frame, and the game thread waits for the render thread's returned storage instead (at most three recordings in flight: the queue's capacity and one executing, or the queue's recording budget where it has one, as on the PS Vita). Without it a frame the render thread falls behind on is dropped and its target passes move into the next frame, or are discarded for want of room, so colour a later frame reads from a target can differ between two runs of the same input. Use it for every probe comparison of two runs (spec M17-D16); the virtual clock keeps the waits out of what the game sees, so hash logs are unchanged. The run ends with `INFO: render: --keep-every-frame: the frame queue dropped 0 frames` | frames may be dropped |
| `--hash-log <file>` | Write the lockstep header (two `#` lines) and then one line per presented frame, `frame <n> tick <t> game_globals=<hash> game_object=<hash> heap=<hash>`: three 64-bit hashes of the game's state (spec M4b §4.3). Needs `--deterministic` (in normal mode the heap would be read while other guest threads may still free it; exit code 2 otherwise). Its folder must exist, and it must not be the `--hash-compare` file; a log that cannot be created stops the start with exit code 1 | no log |
| `--hash-compare <file>` | Compare every presented frame with that hash log (the reference). The first difference ends the run with exit code `3` and the log line `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]`. A reference whose header differs from this run (XBE, arena, mode, epoch, `Z:` cache state or `jsrf.exe` build) is refused at start with exit code 1, naming the field. A reference ended mid-line by `--run-for` is read up to its last whole line, and frames past its end are not compared (`lockstep: reference ends at frame <n>; later frames are not compared`). Needs `--deterministic` (exit code 2 otherwise). The file must exist | no comparison |
| `--mute` | Open no audio device. The mixer still runs (spec M6-D2), so `--audio-dump` still works and a muted run behaves exactly like one with sound. The integration tests use it | sound on the default playback device |
| `--audio-dump <file.wav>` | Write everything the mixer renders to a 48 kHz stereo 16-bit WAV file, whose folder must exist. The file is rewritten once a second, so it is valid up to the last second even if the process dies. It holds the game's sound: keep it out of the repository | no dump |
| `--replacements <file>\|none` | Which decompiled game functions replace their originals (spec M7-D6; see Replacing game functions), on `jsrf.exe` and on `jsrf-native`, where they override the translation (spec M14-D11). `none` replaces none (a pristine run). The file must exist (exit code 2 otherwise); a line naming no replacement, or two replacements of the same function, stops the start with exit code 1 | every replacement except the planted test one |
| `--stack-scrub` | For comparisons (spec M11-D8): every real game replacement row goes through its A/B entry, a row that is not replaced runs its original there, and after every call the guest stack below the call (4 KB) is zeroed. Decompiled code writes nothing to the guest stack while the original wrote its frames there, and the game reads stack it never wrote, so a reference run and a run with replacements are compared with this on in both (`--replacements none --stack-scrub`, then `--stack-scrub --hash-compare`). A row's original that lets other code run stops the run with exit code 5. The log says `game: stack scrub on <n> rows, <m> of them running their original`. Needs `--deterministic` (exit code 2 otherwise) | off |
| `--recompiled all\|<name>[,<name>...]` | Runs the build's translation of the XBE's code (spec M13, `tools/recomp/`) instead of the original: every function that has one, the CRT's and the XDK's included (`all`), or the named ones (`f_0003CA20`). An entry that code jumps or falls into, or one inside a function, runs only when a translation reaches it, and so does a start that lies inside another translated function's instruction (Ghidra's FUN_00100000 inside 0x000FFFD0's MOVZX): x86 callers never reach it through a patch. The build has a translation only when it was configured with the XBE (`build.ps1 -Xbe`), and it must be of the XBE the run loads; otherwise the boot is refused with exit code 1 (`--recompiled: ...`). An address another patch already owns (a game replacement that is on, a `--stack-scrub` row) stays with it. The log says `recomp: <n> translations on, <m> of them patched; <k> addresses left to other patches; <j> inside another translation's code`. Needs `--deterministic` (exit code 2 otherwise) | off |
| `--ab <name>[,<name>...]` | A/B mode for these replacements (spec M7 criterion 3, M9-D7): on the first call and every nth after it, the original runs first on the same state, and a difference in the result, in the game's globals or in the memory the replacement declares it writes (its footprint) ends the run with exit code 5. Each name must be a replacement that is on, not a method or a function with a pointer or reference parameter unless it declares a footprint, because A/B would not compare its writes, and not a row marked lockstep-only (spec M11-D3: the allocator's, whose kernel reservations a snapshot cannot roll back; the hash compare checks those) (exit code 1 otherwise, naming the reason). Needs `--deterministic` (exit code 2 otherwise). With `--recompiled`, the names may also be recompiled rows (`f_0003CA20`, `recompiled` for all of them, or `recompiled:<lo>-<hi>` for those at hex addresses in [lo, hi), for bisecting; spec M13-D11): a compared call runs the translation with its writes logged, undoes them, runs the original from the same registers, and compares the registers, XMM0-7, ST0, the x87 stack, every byte the translation wrote, and the game globals on a function's first comparison and every 64th (`A/B: f_<address> differs from the original at call <n> (ESP 0x<esp>): <what>`). A call whose translation called x86 code (a kernel or library function) or read the time stamp counter is not compared, since that cannot be undone, nor one whose write log outgrew 1M writes or 16 MB, nor one whose call inside it was not compared for any of these reasons; as the process ends the log says `A/B recompiled: <n> comparisons of <m> functions, <k> calls not compared (they called out)`, and as it starts `recomp: A/B on <n> rows, every <n> calls`. | off |
| `--ab-every <n>` | Compare the first call of each `--ab` function and then every nth (n from 1). Needs `--ab` | 64 |
| `--renderer sdlgpu\|gles2\|null\|gxm` | Which renderer draws the game. `sdlgpu` is SDL GPU on Direct3D 12. `gles2` is the PS Vita's renderer (spec M13 §3, M15), OpenGL ES 2.0 with the same programs in GLSL ES, here on an OpenGL ES 2.0 context the desktop driver makes (Windows drivers make one through `WGL_EXT_create_context_es2_profile`); it needs the driver's `GL_EXT_texture_compression_s3tc`, `GL_OES_packed_depth_stencil` and `GL_EXT_blend_minmax` (vitaGL, which implements min/max blending without listing it, is exempt) and 62 fragment uniform vectors for the combiner program, and otherwise refuses with `rhi: the OpenGL ES 2.0 driver lacks ...`. `null` makes no window and no GPU device: each frame is taken and dropped, for headless runs (a CI machine, Linux with no display) and timing that does not depend on a GPU; `--probe-frames` then finds no image. `gxm` is the PS Vita's native libgxm renderer (spec M17): the Vita build accepts it, every other build refuses it as a bad command line (`--renderer gxm is PS Vita only`), and it needs the offline program bank (below, "Running the native GXM renderer"): a bank that is absent, from another build or holding a program libgxm refuses ends the start with exit code 1 and `rhi: GXM bank <path> ...`, before libgxm is initialized. Any other value is a bad command line (exit code 2) | `sdlgpu` (the Vita configuration selects `gles2`; `gxm` becomes its default only when spec M17-D17 passes) |
| `--shader-identities <folder>` | With `--renderer gles2`: write every GLES2 program pair the renderer builds to this folder, once, as the exact identity the Vita's shader cache keys (one `<16 hex digits>.identity` file per pair; a pair seen again is not rewritten). The folder must exist. `tools/shaderseed/` prepares the device's cache records from these files (see Preparing the Vita's shader cache offline). The files hold generated source for the game's shaders: keep the folder outside the repository. Without `--renderer gles2`, or with a folder that does not exist, it is a bad command line (exit code 2) | not written |
| `--gxm-strict-bank` | With `--renderer gxm` (spec M17-D22): any program bank miss, patch failure or refused bank fails the run instead of falling back. Without `--renderer gxm` it is a bad command line (exit code 2, `--gxm-strict-bank requires --renderer gxm`) | off |
| `--gxm-gles2-compat` | With `--renderer gxm`: the developer comparison mode that switches off the documented differences from GLES2 on vitaGL (M17-D1, D16) | off |
| `--gxm-bank <path>` | With `--renderer gxm`: the offline program bank, a device path kept exactly as given. A bank built by an older emitter or another lowering setting is refused, never used | `ux0:data/jsrf/gxm-bank.bin` |
| `--gxm-miss-file <path>` | With `--renderer gxm`: where bank misses are recorded, a device path kept exactly as given | `ux0:data/jsrf/gxm-misses.txt` |
| `--gxm-quantize-lod-bias=on\|off`, `--gxm-half-chains=on\|off`, `--gxm-drop-depth-store=on\|off`, `--gxm-alpha-one-targets=on\|off` | With `--renderer gxm`: the GPU levers 1-4 of spec M17-D12, one option each. **Accepted and stored in `GpuOptions`, but no renderer acts on them yet:** each lever is implemented, measured and then kept or dropped by its own task (plan Task 34), so `=on` and `=off` render identically until then. The value is part of the option (`--gxm-half-chains=on`, one token; in an option file, one line without a value). The bare name, an empty value or anything but `on` and `off` is a bad command line (exit code 2, `--gxm-half-chains needs =on or =off`). The last one given wins, so a command line can switch off a lever an option file turned on | off until a lever is kept, then on |
| `--gxm-display-queue <3\|4>` | With `--renderer gxm`: how many display images are queued ahead, the trial of spec M17-D13. Only 3 or 4 is accepted (exit code 2, `--gxm-display-queue needs 3 or 4`) | `3` |
| `--gxm-scope-windows <first>-<last>[,<first>-<last>...]` | With `--renderer gxm`: sum the renderer's time scopes over these windows of frames and log them at exit, one `GXM time window <first>-<last> <scope>: <microseconds> us over <frames> frames` line per window and scope (spec M17-D17, "Reported"). Frames are counted as the `frame <n>: <fps> fps` lines count them, so `--gxm-scope-windows 121-1111,1171-1441,1531-1621,1681-2941` gives the render-thread cost of the four fast_route213 windows the FPS medians use, with nothing logged during the run. The same windows get the GPU-limit line of spec M18-D1, `GXM gpu window <first>-<last>: ...` (see "Measuring the game thread"). Inclusive ranges from frame 1, at most 64, the syntax of `--rhi-census-windows` (exit code 2 otherwise) | none |
| `--gxm-headroom-bytes <n>` | On the PS Vita native host, with any renderer (spec M17-D3, D22): hold an ordinary cached block of `n` bytes, every 4 KiB page touched, for the whole run, so a route can be checked against the memory the renderer will need. The host takes it after the renderer has held its GPU pools and before the guest starts, and logs `headroom: holding <n> bytes, every page touched`; a block that does not fit, or that is larger than the build's address space allows (4 GiB less 1 byte on the Vita, whose `size_t` is 32 bits: `headroom: <n> bytes do not fit this build's address space`), ends the start with exit code 1. `n` is a whole decimal number of bytes that fits 64 bits (exit code 2, `--gxm-headroom-bytes needs a whole number of bytes`). It is the one `--gxm-*` option that needs no `--renderer gxm`. Parsed, but not used, on `jsrf.exe` | `0` (none) |
| `--cache-opaque-scan=on\|off` | With `--renderer gles2` or `--renderer gxm`, the two renderers that run the opaque-alpha certificate (spec M17-D12 lever 5, D20): meant to cache the certificate's vertex scan by vertex-buffer identity. **Accepted and stored in `GpuOptions`, but neither renderer reads it yet:** both run the scan on every qualifying draw, so `=on` and `=off` render and cost the same until lever 5 is implemented (plan Task 34). Same value rule as the levers above (`--cache-opaque-scan needs =on or =off`). With `sdlgpu` or `null` it is a bad command line (exit code 2, `--cache-opaque-scan requires --renderer gles2 or gxm`) | off until the lever is kept, then on |
| `--gxm-identities <folder>` | With `--renderer null` only: the bank collector (spec M17-D10, D22; plan Task 22) derives the native GXM renderer's program keys for every draw of the run, in the renderer's own texture order (every create and update of a frame before its first draw, its destroys after its last) and in the normal and the `--gxm-gles2-compat` state, and writes one `<16 hex digits>.gxmkey` file per distinct key to this folder (a bounded NV2A vertex key comes with its strict key; a file that exists is not rewritten; each is written atomically). Each is a small text file: a `jsrf-gxm-identity 1` line, then `family:`, `key:` (the key's canonical bytes in lower-case hex, the same hex as a miss-file line), `state:`, `fast-vertex-lowering:` (the collecting build's value; a bank build with the lowering on accepts files collected with it off, a build with it off refuses files collected with it on), `levers:` (empty until a lever under measurement changes programs) and `description:`; the exact format is in `host_common/gxm_identities.h`. The run ends with an `INFO: gxm identities: ... N keys (nv2a-vertex ..., fixed-vertex ..., combiner ..., stage ...)` line. The files hold data derived from the game's shaders, so the folder must exist and must be **outside the repository** (AGENTS rule 3): a folder in a git work tree, or under a directory holding `AGENTS.md` and `CMakePresets.json`, is refused. All frames are retained and NV2A vertex data recorded, as with `--rhi-census`, so this is an observer run, not a timing baseline. With any other renderer, with `--rhi-census`, with a folder that doesn't exist or one inside the repository, it is a bad command line (exit code 2) | not written |
| `--record-frames <first>-<last>` and `--record-dir <folder>` | FrameList recording (spec M17-D18; plan Task 32), on both hosts and any renderer, in a deterministic run (exit code 2 without `--deterministic`, and each option needs the other): before the renderer executes each frame numbered `first` to `last` (one range, from frame 1, at most 10000 frames; the queue never drops them, and the game thread waits for the renderer's returned storage, as with `--rhi-census`, so a recorder that falls behind slows the run instead of piling up kept frames in memory: at most three recordings are in flight), write `frame_<16 digits>.jfrec` to the folder, which must exist and lie **outside the repository** (AGENTS rule 3: the files hold the game's textures, vertices and colour; a folder in a git work tree, or under a directory holding `AGENTS.md` and `CMakePresets.json`, is refused). One file holds the frame's whole `rhi::FrameList` (every command with its payloads, NV2A vertex programs and the constants each draw bound), the descriptions of the textures alive at frame start, the level bytes of the sampled textures the frame reads as they were at frame start, and the colour of every surface (the back buffer, a colour target) the frame reads before it writes it, read back from the recording renderer. A file starts with `JSRFFREC`, its format version and the recording build's bank identity, and ends with a checksum; a reader refuses another version by name. Only GLES2 (`--renderer gles2` on the PC) can read colour back; with another renderer such a surface is stored as unavailable with the reason and replay refuses that frame. Depth and stencil are not recorded or restored, so a replayed frame is exact only when every pass on a surface clears depth and stencil before using them. One `INFO: frame record: frame <n> written (...)` line per file, and `frame record: <n> frames written to <folder>, <u> that cannot be replayed` at the end. The recorder keeps every sampled level the game uploaded, a second copy of the texture memory: use it on the PC | off |
| `--replay-dir <folder>` | `jsrf-native` only (`jsrf.exe` refuses it, exit code 2): replay the recordings in this folder, in frame order, on the renderer `--renderer` selects (`gles2` or `null` on a PC, `gxm` on the Vita), and exit; no `--xbe`, game, translation or kernel is loaded. Before each frame a *restore frame* (numbered 0, never probed) destroys and creates the textures the recording says were alive, gives the sampled textures their recorded bytes (one copy of them, shared by every restore frame) and copies each recorded surface colour back with one point-sampled, unblended quad from a texture whose sides are powers of two (the gxm renderer takes no other); then the recorded frame runs under its own number, and every recorded frame is probed (`--probe-dir` saves the images as `--probe-frames` does), so two renderers can be compared on the same input. The folder must exist and be outside the repository. Output: `INFO: replay: frame <n> restored (<t> textures, <s> with bytes, <c> surfaces) and run` per frame, `replay: <n> of <m> frames replayed` at the end, and exit code 0; exit code 1 when the folder holds no recordings, a file cannot be read, a frame's surface colour was not recorded (`replay: frame <n> cannot be replayed: the colour of <surface> was not recorded (<reason>)`), a recording cannot follow the textures already replayed (replay each recording once, in frame order) or the renderer fails. A recording from a build with other bank identity values is replayed, with one line saying how they differ. It cannot be combined with `--record-frames`. A GLES2 replay of a frame with NV2A draws needs `--gpu-vertices`, as the run that recorded it did (without it: `NV2A draw requires GPU vertex execution`). On the PS Vita a recording file is read into a memblock of its own, outside the 40 MiB heap, so a heavy frame's recording (about 21 MB) fits | off |
| `--replay-draws <n>[,<n>...]` | With `--replay-dir`, `jsrf-native` developer option for the draw-by-draw investigation of a probe difference (spec M17-D16): after the recording, replay it again through each listed draw (draw counts from 1 in command order across the frame's passes, up to 99999, any order; repeats are dropped), each time from its start state: the pass that holds draw `n` ends after it, later commands are left out, and the frame is presented and probed as frame `<frame> * 100000 + n` (`frame_200000123.bmp` is frame 2000 through draw 123). One `INFO: replay: frame <f> through draw <n> run as frame <number>` line each. The folder must hold exactly one recording (`--replay-draws: <folder> holds <k> recordings; give a folder with one`, exit code 1), and the frame must create and destroy no textures (`frame <f> creates or destroys textures, so --replay-draws cannot run it again`) and have at least `n` draws (`frame <f> has <d> draws; --replay-draws <n> is beyond them`), both exit code 1. Without `--replay-dir` it is a bad command line | off |
| `--replay-describe` | With `--replay-dir`, `jsrf-native` developer option: one line per draw of each recorded frame, `INFO: replay: frame <f> draw <n>: pass <p> on the back buffer` (or `on target <id>`) `, <vertex path>, <primitive> of <count> vertices` (or `indices`) `from <first>, stages` (or `combiners`) `, textures <ids or ->, blend off` (or `blend src <s> dst <d> op <o>`) `, depth off` (or `depth func <f> write`/`no write`) `, stencil off` (or `stencil func <f> ref <r> ops <fail>/<depth fail>/<pass>`) `, cull none|front|back`; the factors, functions and operations are the `rhi` enumerators' values (`libs/rhi/include/rhi/draw_types.h`). Each pass and each clear inside one gets a line too, `INFO: replay: frame <f> pass <p> on <surface> begins, clearing ...` and `INFO: replay: frame <f> pass <p> clears before draw <n>: ...` (`colour (r, g, b, a)`, `depth <z>`, `stencil <s>` or `nothing`), because a replay restores neither depth nor stencil and a draw's depth and stencil tests are exact only after such a clear. Without `--replay-dir` it is a bad command line | off |
| `--catch-up <n>` | Logic catch-up (spec M16-D12): at most `n` game ticks per shown frame, a whole number from 1 to 4; `1` is off. The game runs one fixed 1/60 s logic tick per main-loop turn and presents every tick, so a host that shows a frame every 26 ms plays at about 64% speed. With `n` above 1 a tick that runs behind the NTSC field rate (59.94 ticks a second) is left without its scene draw and Present (the game's own flag game+0x74), so the next update runs at once; never more than `n - 1` ticks in a row, and a hitch is paid back over a few ticks, never in a burst (`host_common/pacing/catch_up.h`). It changes what the game does per shown frame: skipped draws step the game's random generator and the particle emitters differently (see "Lockstep" below), so it is a normal-mode option and `--catch-up` above 1 with `--deterministic` is a bad command line (exit code 2). Log line `catch-up: up to <n> game ticks per shown frame (spec M16-D12)`. The pacing line then ends `, game <T> ticks/s`. Both hosts take it | `1` (off) on a desktop; `3` on the PS Vita (`jsrf-native`), where `--deterministic` makes it `1` |
| `--thread-census <windows>` | PS Vita only (spec M18-D1, D10; a PC build refuses it, exit code 2, `--thread-census is PS Vita only`): for each window, how long every thread the host knows ran and on which CPU, each CPU's idle time, the CPU time of threads the process did not register (libgxm's display queue, system threads), and the waits between the game and render threads. `<windows>` are comma-separated ranges of presented frames (`1681-2941`, counted as the pacing line counts them) or of game ticks (`t3600-4400`, game+0x87E0, which catch-up decouples from frames), at most 64. A window opens at the first presented frame at or past its start and closes at the first later one at or past its end; its lines are logged when it closes (see "Measuring the game thread"). It only reads statistics, so it is allowed in deterministic mode. Also from `jsrf.cfg` | off |
| `--game-phase-timers` | Both hosts, normal mode only (spec M18-D1; with `--deterministic` a bad command line, exit code 2, because it installs the draw-tick hook and only runs without the hook stay byte-identical): times each game tick's update, draw and swap phases with three clock reads a tick (the draw-tick hook right after the update, Swap's entry, Swap's exit) and, where the platform has idle clocks (the PS Vita), each CPU's idle time inside the draw phase, and logs a `phases:` line every 30 presented frames (see "Measuring the game thread"). Log line `phase timers: update, draw and swap every 30 frames, draw-phase idle per CPU (spec M18-D1)` (`not on this platform` on a desktop). It installs the draw-tick hook, so the pacing line also ends `, game <T> ticks/s`. Also from `jsrf.cfg` | off |
| `--d3d-discard` | Both hosts, for timing runs only (spec M18-D1; with `--deterministic`, `--probe-frames` or `--record-frames` a bad command line, exit code 2): `xd3d8` records no draw and no texture. Every draw call returns right after its counters, and `CreateTexture` makes no renderer texture, so nothing is uploaded; frames keep their passes, clears and Present, and `Swap` paces as before. Nothing the game can see changes (the D3D shadow state, every return value, `Swap`'s waits), so the game runs exactly the same code, and a run with `--game-phase-timers` shows the game thread's time inside Direct3D recording as the difference in its draw phase. Log line `d3d: recording discarded: no draw or texture reaches the renderer (--d3d-discard, spec M18-D1)`. Also from `jsrf.cfg` | off |
| `--scene-windows <windows>` | Both hosts, any mode (spec M18-D0's scene signature): when each window closes, log the scene the run was in, as numbers and a path that a reference run of the same route on `jsrf.exe` in deterministic mode must match (draws and MiB within 10%, the same file): `scene <w>: draws <x> a frame, runs <y> MiB a frame, file <path>`. The windows are those of `--thread-census` (frames `1681-2941` or game ticks `t3600-4400`, at most 64; exit code 2 otherwise). It reads two counters and a path, so deterministic runs are unchanged by it. Also from `jsrf.cfg` | off |
| `--frame-digest-log <file>` | Both hosts, deterministic runs only (spec M18-D10; without `--deterministic`, or with a file whose folder does not exist, a bad command line, exit code 2): one line per finished frame, `frame <n> <16 hex digits>`, the digest of the bytes `--record-frames` writes for that frame alone (its whole `rhi::FrameList`: every command, record and arena byte, with no start state). It is taken on the thread that records, right before the frame reaches the frame queue, so a frame the queue drops has its line too. Two runs of the same input whose digest logs agree recorded the same frame lists, which a hash log of guest memory alone cannot show: the identity check of the Direct3D recorder (spec M18-D4.9). Each line is flushed as it is written; a run ended mid-line leaves a last line without its newline. Log line `frame digests: one line per finished frame into <file> (spec M18-D10)`. Also from `jsrf.cfg` | off |
| `--d3d-recorder inline\|deferred` | Both hosts (spec M18-D4.5): how `xd3d8`'s Direct3D recorder runs its back, the part of each call that writes the frame list. `inline`, the default, runs it inside each call, as before. `deferred` (deterministic runs only; without `--deterministic` a bad command line, exit code 2) copies each call's packet into a ring and runs frame N's packets on the game thread during Swap N+1, or earlier when the ring is full, so a packet that kept a pointer instead of a copy of what it reads would change the frame lists: with `--frame-digest-log`, a `deferred` run whose digests and hash log equal an `inline` run's shows that every packet is self-contained (spec M18-D4.9). A frame reaches the frame queue one Swap later than in `inline` mode, so a run ends with one frame fewer presented. Log line `d3d recorder: deferred, ring <KiB> KiB: frame N's packets run during Swap N+1 (--d3d-recorder deferred, spec M18-D4.5)`. `thread` (the recorder thread) comes with a later task. Also from `jsrf.cfg` | `inline` |
| `--d3d-ring <KiB>` | Both hosts (spec M18-D10): the size of the recorder's packet ring, a power of two from 64 to 16384 (anything else a bad command line, exit code 2), used by `deferred` mode. A packet over half the ring runs as `inline` mode runs it, once the ring is empty. Also from `jsrf.cfg` | 256 on the PS Vita, 16384 elsewhere |
| `--thread-layout default\|m18` | PS Vita only (spec M18-D5; a PC build refuses it, exit code 2, `--thread-layout is PS Vita only`; any other value is a bad command line too): where the threads run. `m18` puts the game thread (Xbox NORMAL 96, HIGH 80, TIME_CRITICAL 64, LOW 120) and the render thread (96) in the per-CPU queues on CPU0 and CPU1, one each, the timer/DPC thread (112) on CPU2 beside libgxm's display queue, and every other thread in the load-balanced common queue: the other guest threads at 129, 140, 160 and 180, the tick thread at 160, SDL's audio thread at 159 (it places itself at its first callback). `default` leaves every thread where it was before M18. Either way, on the Vita the render loop runs on a thread `main` creates (at 160, with the 512 KiB stack the main thread has; under `m18` on the other CPU from the game's, raised to 96 once SDL's audio thread has started), because a thread's CPUs are fixed when it starts. Also from `jsrf.cfg` | `default` |
| `--game-cpu 0\|1` | PS Vita, with `--thread-layout m18` (spec M18-D5; on a PC build, `--game-cpu is PS Vita only`; without `--thread-layout m18`, or a value other than 0 or 1, a bad command line, exit code 2): the game thread's CPU; the render thread takes the other of CPU0 and CPU1. Also from `jsrf.cfg` | 0 |
| `--render-stall <frame>:<ms>` | Developer option, both hosts: after the render thread has executed frame `<frame>` it holds that frame for `<ms>` milliseconds (1 to 600000) before taking the next, as writing a probe image to the Vita's memory card does for about 9 s while the game goes on recording. The log shows `render stall begins/ends at frame <n>: rhi arena: ...` with the arena counters around it | off |
| `--recording-budget <n>` | `jsrf-native` developer option: how many frame recordings the queue allocates fresh before the game thread waits for the render thread's storage (0 to 8; 0 never waits). `jsrf.exe` refuses it (exit code 1) | `3` on the PS Vita, `0` on a desktop |
| `--recording-arena <MiB>` | `jsrf-native` developer option: the arena every frame recording is given when it is first acquired (0 to 64; 0 lets recordings grow as they need), with 1,024 draw records. On the PS Vita each recording's arena is a memblock of that size allocated at boot, one per `--recording-budget` recording, whose last 4 KiB page is the GPU's overfetch guard (spec M17-D5a); with 0 or `--recording-budget 0` the recordings use the heap. With `--recording-budget 3` it reproduces the Vita's queue on a desktop (on the heap). `jsrf.exe` refuses it (exit code 1) | `8` on the PS Vita, `0` on a desktop |
| `--check-layout` | Only verify that the XBE address range is reserved correctly and that the guest arena and the kernel state slot lie in `jsrf.exe`'s `.arena` image section at their fixed bases `0x02000000` and `0x0A000000` (exit code 1 with `layout check failed: ...` otherwise), then exit | none |

Exit codes:

| Code | Meaning |
|---|---|
| `0` | The guest stopped: it asked to reboot, return to the dashboard or shut down, or every guest thread exited (see below). Also: the window was closed (log line `window closed`), Ctrl+C in the console (SDL turns it into a quit event, so it ends the program the same way), and `--run-for` elapsing (log line `run-for elapsed`). Also `--check-layout` when the layout is fine |
| `1` | Refused to start; the log says why (for example a wrong XBE, a `--data` folder that doesn't exist, symbol data that doesn't match it, an input script with an error (`input script <file>: line <n>: ...`), a recording file, `--hash-log` file or `--audio-dump` file that cannot be created (`audio dump: ...`), a `--hash-compare` reference that is malformed or whose header differs from this run (`--hash-compare <file>: <field>: reference <a>, this run <b>`), a `--replacements` file with an unknown name or two replacements of one function, a game replacement whose original's first bytes differ from its registration (`game replacement <name> at <address>: expected <bytes>, found <bytes>`), an `--ab` name that is not a replacement that is on, no 128 MB below 2 GB to reserve for the guest arena, or no usable GPU: the host needs Direct3D 12, or with `--renderer gles2` an OpenGL ES 2.0 driver, and the log says `rhi: ...`). Also a `--renderer gxm` bank that is absent, from another build or holding a program libgxm refuses (`rhi: GXM bank <path> ...`), a `--recording-budget` or `--recording-arena` given to `jsrf.exe` (they are `jsrf-native`'s), a `--gxm-headroom-bytes` block that does not fit, a Vita frame arena that cannot be allocated (`Vita frame arenas: cannot allocate block <i> ...`), a renderer failure while running (`rhi: ...`; for gxm also a bank miss under `--gxm-strict-bank` or `--deterministic`, a missing vertex program, a full pool or an index of 64,000 or more), a `--replay-dir` folder that holds no recordings (or, with `--replay-draws`, more than one), a recording that cannot be read or replayed (or run through a `--replay-draws` count), or a renderer that fails while replaying |
| `2` | Bad command line, including a malformed `--probe-frames` list, a `--probe-dir` or `--record` folder that doesn't exist, an `--input-script` file that doesn't exist, or `--record` naming the `--input-script` file, a `--hash-log` folder that doesn't exist, a `--hash-compare` file that doesn't exist, `--hash-log` naming the `--hash-compare` file, an `--audio-dump` folder that doesn't exist, a `--replacements` file that doesn't exist, a malformed `--ab` list or `--ab-every` number, `--ab-every` without `--ab`, or a lockstep option (`--hash-log`, `--hash-compare`, `--poke`, `--dump-frame`/`--dump-dir`, `--ab`, `--skip-draw-every`, `--tick-hash-log`, `--tick-dump`) used without `--deterministic` or without what it needs (below), or a `--catch-up` that is not a whole number from 1 to 4 or is above 1 together with `--deterministic`, `--keep-every-frame` without `--deterministic`, `--renderer gxm` on a build that is not for the PS Vita (`--renderer gxm is PS Vita only`), `--thread-census` on such a build (`--thread-census is PS Vita only`) or with a malformed window list, `--game-phase-timers` with `--deterministic`, `--d3d-discard` with `--deterministic`, `--probe-frames` or `--record-frames`, a malformed `--scene-windows` list, `--frame-digest-log` without `--deterministic` or naming a file in a folder that doesn't exist, `--d3d-recorder` other than `inline` or `deferred`, or `deferred` without `--deterministic`, a `--d3d-ring` that is not a power of two from 64 to 16384, `--thread-layout` on a build that is not for the PS Vita (`--thread-layout is PS Vita only`) or other than `default` or `m18`, `--game-cpu` on such a build (`--game-cpu is PS Vita only`), other than 0 or 1, or without `--thread-layout m18`, a `--gxm-*` option other than `--gxm-identities` and `--gxm-headroom-bytes` without `--renderer gxm`, a lever or `--cache-opaque-scan` without `=on` or `=off`, a `--gxm-display-queue` other than 3 or 4, a malformed `--gxm-scope-windows` list, a `--gxm-headroom-bytes` that is not a whole number, `--cache-opaque-scan` without `--renderer gles2` or `gxm`, `--gpu-vertices` with `--renderer gxm` (gxm always runs NV2A vertices on the GPU), or `--gxm-identities` without `--renderer null`, together with `--rhi-census`, or naming a folder that doesn't exist or lies inside the repository, `--record-frames` that is not one range `<first>-<last>` from frame 1 of at most 10000 frames, without `--record-dir` (or the reverse) or without `--deterministic`, a `--record-dir` or `--replay-dir` folder that doesn't exist or lies inside the repository, `--replay-dir` together with `--record-frames`, or `--replay-dir` on `jsrf.exe`, `--replay-draws` or `--replay-describe` without `--replay-dir`, `--replay-draws` that is not a comma-separated list of draw counts from 1 to 99999, or a hybrid-only option (`--check-layout`, `--ab`, `--ab-every`, `--stack-scrub`, `--recompiled`, `--skip-draw-every`, `--tick-hash-log`, `--tick-dump`) given to `jsrf-native` |
| `3` | `--hash-compare` found a difference: `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]` |
| `4` | Deterministic run stopped: the run token was held for 10 s without progress (log line `lockstep: token held by thread <id> for 10 s at EIP <addr> [<symbol>]`), or no guest thread could run (`lockstep: deadlock ...`) |
| `5` | A/B mode found a difference: `A/B: <name> differs from the original at call <n>: <what>`, where `<what>` is the first differing register (`EAX`, `EDX:EAX` or `ST0`, original value then replacement value) or `memory at 0x<address>: original 0x<a>, replacement 0x<b>`. Also `A/B: <name>'s original let other code run at call <n> ...` when the original waited or moved the virtual clock, which A/B cannot isolate, and `stack scrub: <name>'s original let other code run ...` under `--stack-scrub` |
| `6` | A decompiled function reached a path that its survey showed was dead in this binary, or a kernel service it needs is missing (spec M11-D4): `game: unreachable path reached: <what> (spec M11-D4)` |
| `0x7A` (122) | Stopped at a trap: the game called something not implemented yet |

In deterministic mode `--run-for` counts virtual seconds, and the log says `lockstep: deterministic mode, paced` (or `unpaced`).

#### Lockstep: hash logs, the warm cache and developer options

A hash log is the proof that two deterministic runs played the game identically. Each line holds the presented frame's number, the game's own tick counter (`*(*(0x22FCE0)+0x87E0)`, which differs from the frame number) and one hash per region: `game_globals` (the game's `.data`/`.bss` with the CRI, Direct3D and DirectSound globals, `0x1EB760`-`0x27E074`), `game_object` (the 0x8840-byte main-loop object) and `heap` (every committed page of the memory the game allocated with `NtAllocateVirtualMemory`). Words that only count time (the debug object count, the frame-rate and profiling dwords of the game object) are hashed as zero. In deterministic mode every guest thread runs guest code on its own stack in the memory arena and host code on a separate host stack there (spec M4b-D13), so stack addresses are the same in every run and nothing the host leaves on a stack reaches game memory; the kernel's own state also sits at a fixed address, in a slot at `0x0A000000`, in `jsrf.exe`'s own image (a deterministic run is refused without it). The first header line is `# jsrf-lockstep 3` and the second ends with `host hybrid|native host-sha1 <SHA-1 of the executable>`: `--hash-compare` refuses a hash log written by another build of `jsrf.exe` when this run is `jsrf.exe` too, naming `host-sha1`, and accepts one written by `jsrf-native` of any build (Windows or Linux) (`jsrf.exe` and `jsrf-native` leave the same bytes on the guest stack and the same MXCSR around host calls, so their runs compare, spec M14-D10; run the hybrid host with `--recompiled all`, with the same `--replacements` choice on both hosts, the default or `none`). A hash log from before the host field (`# jsrf-lockstep 2` or 1) is refused. The hash is computed in the game thread's `Swap`, so a run with `--hash-log` or `--hash-compare` reads about 16 MiB per frame.

Compare runs only when `Z:` is warm. The first run on an empty `--userdata` copies the disc to `Z:` (about 22 s) and the game keeps filling it until the garage, so first take a normal boot (or any run) with that `--userdata` to the garage (at least 60 s with `tests/integration/inputs/new_game.txt`), then copy the folder for each run, since a run also changes `Z:`. A deterministic run on a cache without the copy's last file (`Media/Cache/JSRF_CACHE_COMPLETE.CMP`), or with a half-finished `~` file, logs `lockstep: cold Z: cache, this run is not comparable`, and its hash log says `zcache cold`, so `--hash-compare` refuses to compare it with a warm one. Recordings (`--record`) start with the same two header lines.

Developer options (all need `--deterministic`, like `--hash-log` and `--hash-compare`; they hold or change game memory, so keep their folders outside the repository):

| Option | Meaning |
|---|---|
| `--poke <addr>=<dword>@<frame>` | Just before frame `<frame>` is hashed, write the dword (hex, with `0x`) at the 4-byte-aligned address `<addr>`, which must lie inside the mapped XBE (`0x00011000`-`0x00289000`); log line `lockstep: poked 0x<addr> = 0x<value> at frame <n>`. Repeatable. A planted divergence for checking that `--hash-compare` catches one |
| `--poke *<pointer>+<offset>=<dword>@<frame>` | The same, behind a pointer: at that frame, read the dword at `<pointer>` (inside the mapped XBE, 4-byte aligned) and write at that value plus `<offset>` (hex, a multiple of 4), only into the XBE or committed heap memory. For example `*0x0022FCE0+0x7F34=0x80000001@4700` sets game variable 0x1B3 in the main-loop object, which offers saving in the pause map (spec M8-D2). Log line `lockstep: poked 0x<addr> (*0x<pointer>+0x<offset>) = 0x<value> at frame <n>`, or `lockstep: poke ... skipped: ...` when the pointer is 0 or leads outside guest memory |
| `--dump-frame <n> --dump-dir <folder>` | At frame `<n>`, write each hashed region as `<region>.bin` and a `map.txt` (which guest addresses each part of the file holds, and a `stack <id> 0x<low> 0x<high>` line per guest thread's OS stack, for information) into the existing folder; log line `lockstep: frame <n> dumped to <folder>`. Excluded words are written as zero |
| `--tick-hash-log <file>` | Like `--hash-log`, but one line per game tick in pacing mode 0, taken after the update and before anything is drawn: `frame <tick> tick <tick> ...`, the same three regions (spec M16-D12). The draw-tick hook (a game patch of the game's only RDTSC, 0x0015FA20, `symbols/game_patches.csv` row `draw_tick`) takes them; a run without this option or the two below does not install it. Hybrid host only (`jsrf-native` refuses it, exit code 2). Its folder must exist, and it must not be the `--hash-log` file |
| `--tick-dump <tick> --dump-dir <folder>` | Like `--dump-frame`, at that game tick, at the same point as `--tick-hash-log` (the dump's frame number is the tick). Not together with `--dump-frame`. Hybrid host only (`jsrf-native` refuses it, exit code 2) |
| `--skip-draw-every <n>` | Leave every tick whose game tick `t` has `t % n == n - 1` (n from 2 to 1000) unpresented: the hook sets game+0x74, the game's own flag for an unpresented tick, so the scene draw 0x000131F0 and Present do not run, and waits for the next field in place of Present. With `--tick-hash-log` and `--tick-dump` this measures what the draw contributes to the game's state; log line `draw tick: the draw and Present of every tick with tick % <n> == <n-1> skipped`. Hybrid host only (`jsrf-native` refuses it, exit code 2) |

Skipping the draw changes the game's later state (spec M16-D12, `docs/superpowers/notes/2026-10-16-m16-full-speed-facts.md`): the draw steps the game's seeded random generator 0x00251F28 and marks the particle emitters it saw, which their next update needs before it spawns. So a run with `--skip-draw-every` diverges from one without it, by design of the game. Logic catch-up (`--catch-up`, which runs ticks without drawing them to keep real time) does the same thing on purpose, as the user ruled on 2026-10-17 (spec M16-D12): it is a normal-mode option, never part of a deterministic or lockstep run, and the Vita defaults to it only outside `--deterministic`, so hash logs and the devkit's deterministic probe routes are unchanged.

To find the dword that made two runs diverge at frame `<n>`: repeat both runs with `--dump-frame <n>` and a different `--dump-dir` each, then run `python tools/lockstep_diff.py <dirA> <dirB>`. It prints `first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>` (exit 1), or `no difference` (exit 0). Its unit tests are the `lockstep_diff` ctest.

#### Replacing game functions

The decompiled game functions live in `game/` (spec M7, M9): portable C++ in `game/src/`, one directory per area (the RNG, the matrix stack in `matrix/`, the math library in `math/`, the heap and XAPI's virtual memory in `xapi/`, the CRT's `malloc` family and `_atol` in `crt/`, and M12's `progress/`, `media/`, `graffiti/`, `text/`, `task/`, `collision/`, `draw/`, `motion/`, `random/`, `digits/` and `common/`, each with a README), and the x86-only layer that binds them to the original in `game/hybrid/`. Each is a row of its area's override list (`game/overrides/<area>.inc`, which both hosts expand; on this host, `game::replacements()`), that names the original's convention and address, the C++ function and the original's first bytes; the host checks those bytes and writes a JMP over the original at start, to a small stub that calls the C++ and gives the caller back its ECX and EDX, and EAX when the result is not in it (spec M12-D13). Run `python tools/decomp_progress.py` to see how many of the game's 6,334 functions (and how many bytes of its code) are replaced, in total and per XBE section; the count includes the 1,708 game functions among the 1,713 that Ghidra never defined (`symbols/discovered_functions.csv`), and library functions the game calls (origin `xdk` or `crt` in `symbols/functions.csv`) count on a line of their own. `python tools/decomp_frontier.py` lists the game functions that can be decompiled next: those whose callees are all decompiled (`--layers` for the bottom-up layers, `--window <lo>-<hi>` for one area, `--blockers` for what keeps the others waiting). The working M16 branch also has native stereo nibble decoding and read-only key interval search, with original/native A/B checks; their Vita timing and profiling evidence is in the [optimization guide](docs/optimizations.md), including open production/FPS gates. By default every replacement is on except `planted_rng_next_unit`, a deliberately wrong `rng_next_unit` that exists to test the checks below. A `--replacements` file changes the set, one line each, in order: `name` turns a replacement on, `-name` turns it off, `-*` turns them all off, and blank lines and lines starting with `#` are skipped. For example, to run the planted replacement in place of the real one:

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
- the guest arena, the very first line: `arena: 128 MB at 0x02000000`. Every guest allocation comes from that fixed range, so a run lays memory out the same way every time. The range is part of `jsrf.exe`'s own image (its `.arena` section), so nothing else can occupy it. Each time the guest's memory passes another 16 MB, a line `arena: high water <n> MB reserved, <m> MB committed, largest request <k> KB` reports it;
- the XBE being identified;
- the game replacements, before the patch counts line: `game: 318 functions replaced: rng_seed, rng_next15, rng_next_unit, ...` (`game: 0 functions replaced` with `--replacements none`); with `--ab` also `game: A/B on <names>, every <n> calls`, and as the process ends `A/B: <n> comparisons (<name> <n>, ...)`, the count per function; with `--stack-scrub` also `game: stack scrub on <n> rows, <m> of them running their original`; with `--recompiled` also `recomp: <n> translations on, <m> of them patched; <k> addresses left to other patches; <j> inside another translation's code`;
- the patch counts line:

      patched 24 fs: sites; XDK: 154 registered, 16 trapped, 73 native; kernel: 99 implemented, 21 trapped

  *Registered*: XDK functions replaced by our code. *Trapped*: functions that stop the game with a trap until they are implemented. *Native*: original XAPI functions that run unmodified. *Kernel ... implemented*: kernel functions and variables we provide. The numbers move as the project progresses;
- the GPU device, created before any game code runs:

      rhi: SDL GPU device direct3d12

  The driver name is always `direct3d12`: the renderer's shaders are DXBC, which only SDL's Direct3D 12 driver accepts. With `--renderer gles2` the line is `rhi: GLES2 device opengles2`. If no GPU device can be created the host logs why and exits with 1. With `--probe-frames`, each probed frame adds a `probe frame <n>: ...` line (see the options above). Once the game presents frames, the log also gets `frame <n>: <fps> fps, game QPC drift <x>%` every 600 frames. The drift is measured by calling the game's own `QueryPerformanceCounter` (at the start and end of the interval) and comparing the time it reports with host time: about 0% when our replacement is in place;
- the input source, right after the GPU device: `input: source live` (SDL gamepads and the keyboard), or `input: source script <file>` with `--input-script`; with `--record` also `input: recording to <file>`. If SDL's gamepad subsystem cannot start, live input warns `input: SDL gamepads unavailable (<reason>); keyboard only`. When the game first looks for controllers (about 1 s in, after the device is created) the log gets `input: port 0 connected`, and later `input: port <n> connected` or `disconnected` whenever a controller comes or goes;
- the entry point being called, the game's main thread being created, and the entry thread ending. These lines come from the entry thread. The game's main thread (the next bullet) starts at the same time, so its lines can come before the entry thread's last two;
- XAPI's startup mapping the drives, on the game's main thread. Opens print the Xbox path, the host path and the status (`NtOpenFile` / `NtCreateFile`), and links print the link, its target and the status (`IoCreateSymbolicLink`). It opens the hard disk's partition 1 (`hdd\`), links `D:` (`IoCreateSymbolicLink "\??\D:" -> "\Device\CdRom0"`), creates the title's `TDATA` and `UDATA` folders and their `5345000a` subfolders under `hdd\` and links `T:` and `U:` to the `5345000a` folders. In `UDATA\5345000a` it creates `TitleMeta.xbx`, `TitleImage.xbx` and `SaveImage.xbx`. Then it opens `partition0` and reads the cache-partition table (`NtReadFile "\Device\Harddisk0\Partition0": first read ...`). On a first run with a fresh `--userdata` it formats cache partition 5 (`format \Device\Harddisk0\Partition5: emptied ...`); later runs with the same `--userdata` skip the format. Last it links `Z:` (the utility drive) to that partition. No file under `D:\Media` is read in this stage: the game opens its first one only after `Direct3D_CreateDevice` (below);
- the device being created, by our Direct3D replacement (`xd3d8`), with the game's present parameters (the vblank source starts here: a 59.94 Hz clock whose timer runs the game's vblank callback. `Swap` paces on it like the Xbox's: each frame waits only for the flip two frames back, so the game runs at most at 59.94 fps and a slower frame keeps its own length instead of being rounded up to whole vblanks; a `--deterministic` run waits for the next vblank after every `Swap`, as before):

      d3d: CreateDevice 640x480, 2 back buffers, interval ONE

- the game's first read from the disc, the font file (`NtCreateFile "\??\D:\Media\Font\TNRoman.bin"`, then `NtReadFile ...: first read of 5632 bytes at offset 0`);
- once the game draws, one line per kind of draw it uses, the first time it uses it. The numbers are the primitive type and the vertex count (for `Begin/End`, the number of vertex-data calls) of that first draw:

      d3d: first DrawIndexedVertices (prim 5, 6)
      d3d: first DrawVertices (prim 6, 4)
      d3d: first Begin/End (prim 6, 10)

  The kinds are `DrawVertices`, `DrawIndexedVertices`, `DrawVerticesUP`, `DrawIndexedVerticesUP` and `Begin/End`. These are the lines of a real run (the timings can differ slightly between runs). The first two come within a second of the device being created (about 0.2 s after it in that run), and the `Begin/End` line follows about 42 seconds into the run (42.1 s after the log started in the run recorded in the [trap-loop note](docs/superpowers/notes/2026-10-02-m3a-trap-loop.md));
- every 600 presented frames (about 10 s), the draws of those 600 frames, logged by `xd3d8`'s `Swap`:

      d3d: draws <executed> executed, <skipped> skipped (<reason>: <n>, ...)

  For example `d3d: draws 1541 executed, 0 skipped (none)`. A skipped draw is one `xd3d8` cannot render yet. Each reason is listed with its count, only when it is nonzero, and `(none)` stands for no skips. The reasons are `state` (a render-state value with no equivalent, including flat/non-solid states on the new primitive conversions), `fvf` (a vertex format it cannot read), `prim` (a topology without a recorder conversion), `vsh` (a vertex program `xd3d8` cannot run), `decl` (a vertex-shader declaration type it cannot read) and `range` (vertices outside their buffer, which happens when the game reuses memory in a transition frame). Each cause also gets one warning line the first time it happens. During the logos and the warning the line reads `0 skipped (none)`; from the title on, only `range` may appear (spec M3b §4.3), for example `d3d: draws 282942 executed, 0 skipped (none)`;
- every 600 presented frames and at exit, the Direct3D recorder's counts and its must-be-zero counters (spec M18-D10), logged by `xd3d8`'s `Swap` and, at exit, by the render thread:

      d3d recorder: <mode>, ring <KiB> KiB, packets <n> (<MiB> MiB), check points <n>, waits: room <n> (<ms> ms), oversize <n> (<ms> ms), lag <n> (<ms> ms); boosts <n> (<ms> ms), timeout wakes <n>, log drops <n>, back block peak <bytes>, scratch peak <bytes>, vertex pool peak <small>/<full>
      d3d recorder faults: lost wakes <n>, foreign entries <n>, back heap allocations after frame 600 <n> (pool <a>, scratch <b>, block <c>)

  `<mode>` is `inline` or `deferred` (`--d3d-recorder`), and the ring is 0 KiB in `inline` mode, which has none. `packets` counts the calls' packets and the bytes a staged copy of them takes. `room` counts the times a full ring made the game thread run the back (`deferred`), `oversize` the packets over half the ring, `lag` the Swaps that ran the previous frame's packets. `scratch peak` is the most the back's vertex scratch has held, and `vertex pool peak` the most draws' vertex records in use at once in each of the pool's two classes (spec M18-D4a). `foreign entries` counts Direct3D calls made on a thread other than the one that created the device (the vblank wait and the raster status excepted), which must stay 0: the front's state has no lock (spec M18-D4.1); the first one is also warned once. `pool` counts the draws after frame 600 whose vertex records the pool had no room for, which went to the heap. The thread's counts (check points, boosts, timeout wakes, log drops, lost wakes), the back's block and the scratch's growths read 0 until the recorder thread exists;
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

      frame 1201: 59.94 fps, game QPC drift 0.00%, tick 1200

Once the game object exists, the line ends `, tick <k>` (spec M18-D10): the game's own tick counter (game+0x87E0) when the line is written, after `, game <T> ticks/s` when that is shown, so a window of a run can be chosen by scene time even when catch-up shows fewer frames than the game runs ticks.

From here the game keeps running: the process no longer stops at a trap. It runs until you close the window, or until `--run-for` ends it (log line `run-for elapsed`, exit code 0). Anything the game calls that is still unimplemented stops it with a `TRAP` line and exit code `0x7A`:

      TRAP xdk <function> (<address>) called from <caller> [<caller>]

Each trap line names the missing function and where the game called it from. The boot no longer stops at a trap: the integration test (see Tests) checks that the game reaches the title screen and runs 20 seconds past it without one.

If the host crashes instead, the log contains a `CRASH` block with registers and a symbolized stack, and `jsrf-crash.dmp` is written next to the log.

#### Measuring the game thread (spec M18)

M18 measures the PS Vita's game thread before it changes anything (spec M18-D1). These lines appear only with their options; milliseconds have two decimals and "a frame" means divided by the window's presented frames.

- `--thread-census` (PS Vita), when each window closes:

      thread census <w>: <frames> frames, <ticks> ticks, <ms> ms a frame
      thread census <w> <name> (0x<id>): <ms> ms a frame on cpu <c>, <n> cpu changes, priority <p>, cpus 0x<mask>
      thread census <w> cpu<i>: idle <ms> ms a frame, <n> switches
      thread census <w> other work: <ms> ms a frame
      thread census <w> waits: game acquire <ms> (gpu fence <a>, queued <b>, executing <c>, other <d>), render pop <ms>, render fence idle <ms> ms a frame

  `<w>` is the window as given. The thread lines cover every thread xplat created (named as created: `xbe entry`, `xbox tick`, `xbox timers and DPCs`, and each guest thread as `xbox thread 0x<start routine>`: `0x00147FB4` is the game thread, `0x0013B1C0` and `0x0013B230` CRI's vsync threads, `0x0013B2A0` its ADX server), `main (render)` and `SDL audio`; `<id>` is the thread's SceUID, `<ms>` its run time (`sceKernelGetThreadInfo`), `<c>` the CPU it last ran on. A thread gone by the window's end reads `exited during the window`. `other work` is the CPUs' busy time (`sceKernelGetSystemInfo`) less the listed threads' run time. In the waits line, `game acquire` is the game thread waiting for a frame recording, split by who held the oldest outstanding one while it waited: parked until the GPU's fence passed, still queued, or being executed; `render pop` is the render thread waiting for the game; `render fence idle` is the render thread waiting for a parked recording's fence with no frame to execute. A window the run never closed logs `thread census <w>: not reached` at exit.
- PS Vita: each thread when it first appears (looked for once a second), and every thread again when a `--thread-census` window closes (spec M18-D10):

      thread <name>: priority <p>, cpus 0x<mask>, queue <individual|common>

  with the thread's current priority and CPU mask from `sceKernelGetThreadInfo`; `individual` for priorities 64 to 127 (a CPU's own queue, which each CPU serves first), `common` for 128 to 191 (one queue every CPU takes from). The names are the census's, with `main` for the process main thread, which only waits for the render thread (`main (render)`) on the Vita. Check them against `--thread-layout`'s table. A desktop gives no thread statistics and logs none. Under `--thread-layout m18` the render thread also logs `render thread: priority 96 from frame <n> (spec M18-D5)` when it raises itself.
- `--renderer gxm` with `--gxm-scope-windows`, at exit, one line a window (the GPU-limit signals of stop rule G1):

      GXM gpu window <a>-<b>: gpu waits <x> ms a frame (<y> with a frame queued); submit to fragment mean <m> ms, max <M> ms, <n> of <k> frames over 15.5 ms, <d> display-bound

  `gpu waits` is the render thread's time inside `execute()` waiting on GPU notifications (frame slots, texture and target retirement), and `with a frame queued` the part of it during which the game had already pushed the next frame. `submit to fragment` runs from the submission of a frame's last scene to its display-queue callback, which libgxm calls once the GPU has finished the frame; a callback that started right after the previous one's flip may have found its frame finished earlier, so it counts as `display-bound` and not in the mean, max or `<k>`. With no GPU-bound frame the second half reads `submit to fragment: no GPU-bound frame, <d> display-bound`.
- `--game-phase-timers`, every 30 presented frames:

      phases: update <u>, draw <d>, swap <s> ms a tick; draw-phase idle cpu0 <a>, cpu1 <b>, cpu2 <c> ms; frames <f0>-<f1>, ticks <t0>-<t1>

  `update` runs from one Swap's exit to the next draw-tick hook (0x0015FA20, right after the update returns), `draw` from the hook to Swap's entry, `swap` is Swap itself, each a mean over the window's ticks; the idle times are each CPU's idle clock (`sceKernelGetSystemInfo`) during the draw phase, a mean over the window's draw phases, and read `draw-phase idle not on this platform` on a desktop. A window with ticks that reached no Swap (catch-up, or the game's own unpresented ticks) appends `; unpresented ticks <n> (<ms> ms each)`: such an interval runs from one hook to the next and mixes a draw with an update.
- Always, on both hosts, every 600 presented frames and once more when the run ends, totals since the run started (spec M18-D5's audio counters):

      audio: late mix ticks <n> (max <ms> ms), underruns <n>, adx wake p50 <a> p99 <b> max <c> ms (<k> wakes)

  `late mix ticks` counts the mix clock's 10 ms ticks whose DPC ran more than 10 ms after its boundary, with the latest any ran; `underruns` counts the playback device asking for more audio than was queued, once audio has been queued for 2 s (SDL's get-callback; 0 with `--mute`); `adx wake` is CRI's ADX server's wake-to-run time, from the `NtResumeThread` that ended its own suspension to its return from `NtSuspendThread`, to 20 µs. They are host clocks only, so deterministic runs are unchanged by them. The device queues its 50 ms cushion of silence with the mix clock's first output, so nothing is queued, and nothing can run short, before the game's sound starts.
- `--scene-windows`, when each window closes:

      scene <w>: draws <x> a frame, runs <y> MiB a frame, file <path>

  `draws` counts every draw call the game made in the window, `runs` the guest bytes the recorded draws read (each draw's vertex range times its stride, plus 2 bytes an index: the same on every renderer), both divided by the game's own Swaps in the window; `file` is the Xbox path, as the game gave it, of the last file it opened before the window (`(none)` before any). Under `--d3d-discard` the runs read `runs discarded`. A window the run never closed logs `scene <w>: not reached` at exit.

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

**Recordings** (`--record <file>`) use the same format: the first read of each port, then one line per change, and a `disconnect` line when a controller is unplugged, so a recording plays back with `--input-script`. An unplug is reproduced. What a replay does not reproduce: a script connects every port it names from the start, so a controller that arrived mid-run replays as connected from the start (neutral until its first change), and its poll indices count from boot, so its recorded presses play back early; a controller plugged back in after an unplug is not reconnected (no line may follow a `disconnect`); and a device swap on a port (a gamepad taking port 0 from the keyboard) is not recorded. A script plays back the same button presses at the same reads; the game itself may still differ between runs where it depends on timing (exact replay is milestone M4b). `tests/integration/inputs/new_game.txt` is the script the integration test uses: START presses from the title into New Game, then A presses through the GG's Garage talk. Two longer routes go further, for runs by hand (no ctest runs them): `garage_free_roam.txt` (`fast_route213.txt`, the rest of the garage talk, then skating and grinding round the garage until the player leaves for Rokkaku-dai Heights, to poll 9020; `--run-for 160`) and `rokkaku_stage.txt` (the same to poll 4640, then turns, jumps and long runs through the stage's streets, to poll 11100; `--run-for 190`). The recompiler's coverage work checks the translation over them (`docs/superpowers/notes/2026-10-18-recomp-table-coverage.md`). `scripts/live_keys_check.ps1` plays the game with live input by injecting Enter and Z key presses into the window (a keyboard check without a person; it needs an unlocked, otherwise idle desktop).

## Tests

`build.ps1` runs them automatically (`ctest --preset <preset>`):

| Test | What it checks |
|---|---|
| `unit` | doctest unit tests for the libraries and host components: `xplat` (including audio output on SDL's dummy driver, and input: the pad and key map, and a virtual SDL gamepad and pushed key events on a hidden window), `xkrnl`, `xapi` (including the nine XPP input replacements over a fake input source, the Xbox XInput structure layouts and an exact table of the replacements), and `rhi` (frame list validation including the M3b commands and the arena, the frame queue, the null backend's recorded draws and textures, the probe statistics and dHash, the fixed GPU programs, and both GPU backends on a hidden window, each scene once on SDL GPU and once on the OpenGL ES 2.0 backend: clears, draws, stencil masking, mid-frame depth-stencil clears, depth through the viewport's depth range, culling by D3D's winding rule, min and max blending, render targets, probe readback and the register-combiner programs against the CPU reference within 2/255, each backend skipped on a machine without Direct3D 12 or without an OpenGL ES 2.0 driver; and the GLES2 backend's mappings, uniform unpacking, uniform names and its driver checks, vitaGL's included), `xmem` (guest addresses), the game core (the RNG, `Float4` against its scalar reference, and the matrix stack, each on guest memory at a non-zero base), `xgraphics` (Morton unswizzle, pixel expansion), `xshader` (the vertex-program decoder, each interpreter opcode and NV2A rule, one whole program end to end, and the register-combiner reference: every input and output mapping, products, dot products, mux, sum, constants, the final combiner, texture modes and two of the game's programs worked by hand), `xd3d8` (the device, Clear/Swap, the vblank source, resources, render targets, the default state, state → pipeline mapping, the pixel key and the combiner configuration, samplers, textures, the vertex path, vertex programs, fixed-function lighting and texture coordinates, the shadow-volume sequence, and an exact table of its replacements) and `xdsound` (buffers, play cursors, worker threads, the Xbox ADPCM decoder, the mixer's read lead, resampling, gains, loops and 3D model, deferred 3D settings, the mix clock and the WAV output, and an exact table of its 50 replacements). The host tests (including the input-script parser and writer, the script, recording and live input sources, and the command line) run only in the x86 presets |
| `validate_symbols` | The committed `symbols/*.csv` match their format and the verified binary facts |
| `lockstep_diff` | The unit tests of `tools/lockstep_diff.py`, the tool that names the first differing dword of two `--dump-frame` folders (python) |
| `bisect_replacements` | The unit tests of `tools/bisect_replacements.py`, with a fake runner and a stand-in for `jsrf.exe` (python) |
| `decomp_progress` | The unit tests of `tools/decomp_progress.py`, on a small table and on the repository's own (python) |
| `decomp_frontier` | The unit tests of `tools/decomp_frontier.py` (spec M12-D3), on synthetic symbol files (python) |
| `recomp` | The unit tests of the static recompiler `tools/recomp/` (spec M13): which flags it computes, the static x87 stack, calls, jump tables and their bounds, the starts it finds, claims and demotes, the coverage guard (table jumps, vtables, call tables, function pointers, registered routines) and what it refuses, on hand-assembled functions; and that `tests/recomp/generated/` (their translation, which the `unit` test runs) is what the translator writes now (python) |
| `recomp_format_guard` | The stale-translation guard (`tools/recomp/format.cmake`, spec M16-D13): a translation folder whose `recomp_generated.h` has no `JSRF_RECOMP_FORMAT` stamp, or another format than `tools/recomp/recomp.py`'s `TRANSLATION_FORMAT`, stops the configure, and the current format passes (cmake script) |
| `layout_check` | `jsrf.exe` really owns VA `0x11000`–`0x288620`, its `.arena` image section holds the guest arena at `0x02000000` and the kernel state slot at `0x0A000000` |
| `header_overwrite` | A process linked like `jsrf.exe` turns its own PE header page into the XBE/PE hybrid header (XBE header bytes plus `"MZ"`, `e_lfanew` and a copy of the NT headers) and checks that SEH, minidumps, TLS and module queries still work (spec M2-D3) |
| `integration` | Needs `-Xbe`; takes about 5 minutes. Runs every integration case except the input, lockstep, render, audio, diff and save ones (`--test-case-exclude=input:*,lockstep:*,render:*,audio:*,diff:*,save:*,recomp:*`). Boots the real XBE five times, each with a fresh `--userdata`, `--hidden-window`, `--input-script tests/integration/inputs/none.txt` (an empty script, so a physical gamepad cannot drive the runs), `--run-for 60` and `--probe-frames 190,550,915,1280,1940,2650,2750,2850`, and checks the M3b exit criteria on each run: the ordered `\Media\Title\` opens up to the first `Title*.dat` match `tests/golden/title_path.txt` (the `NtCreateFile` lines for `\??\D:\Media\Title\LogoE.dat` and `TitleE.dat`); XAPI's startup links `D:`, `T:`, `U:` and `Z:`; the GPU device is `direct3d12`; each probe line names exactly its frame; the probe of each logo screen and of the warning (frames 190 to 1940) has at least 2% of its pixels different from that screen's clear colour, and the three title probes (2650, 2750, 2850) at least 30%; the `d3d: draws` lines from the title on report no skipped draws except for reason `range`; no `TRAP` and no `CRASH`, and the process ends by `--run-for` with exit code 0 at least 20 s after the `Title*.dat` open; frame 1000 is presented within 20 s of it; and every `frame <n>` line after it reads 59.94 fps ±5% with a game QPC drift within 1%. Run it on an otherwise idle machine: the first window after the title (`frame 3001`) contains the title's first frames and three probes. In five runs on `win-x86-debug` it read 59.58 to 59.69 fps with no frame dropped, about 2.6 fps above the 56.94 floor. Before the final-review fixes it dropped 12 or 13 frames (3 or 4 to one-time GPU object creation at the title's first frame, 9 to the probes) and read about 58 fps, and a GPU-heavy program running alongside took two runs below the floor. With the process limited to 4 logical CPUs it reads about 56 fps and fails (facts note §10.1.1). A failing run keeps its log in the temp folder and names it. It also checks that the host refuses a corrupted patch table; that it refuses a `--data` folder that doesn't exist (no game files needed); that a crash on a guest thread reaches the crash filter; and that a guest request to return to the firmware ends the process with exit code 0 while another guest thread is still logging (the last two also need no game files) |
| `integration_input` | Needs `-Xbe`; takes about 9 minutes. Run it on an otherwise idle machine: the pacing check (frame 3001 at the title load) fails when another program takes most of the CPU (a 56.52 fps window was seen with a 15-core process running alongside) (`ctest --preset win-x86-debug -R integration_input` runs it alone). Boots the real XBE five times with `--input-script tests/integration/inputs/new_game.txt`, each with a fresh `--userdata`, `--hidden-window` and `--run-for 75`, and checks the M4a exit criterion 1 on each run: `input: source script <file>` and `input: port 0 connected` are logged; the stage marker is in the log (the g_park BGM opens, then `\Partition5\Media\Mission\mssn0101.bin` and `\Partition5\Media\Stage\Stg00_.bin` are read from the cache: the GG's Garage; the plain opens of those files at about 4-5 s happen in every boot and do not count); no `TRAP` and no `CRASH`; the process ends by `--run-for` with exit code 0; and every `frame <n>` line after the `Title*.dat` open reads 59.94 fps ±5% with a game QPC drift within 1%. Then criterion 2: a sixth boot plays the script (plus a second controller that is connected from the start and unplugged at poll 2000, which runs the game's hot-plug path) with `--record`, the log must show `input: port 1 disconnected`, the recording must hold the `disconnect` line and its changes must equal the script's (same poll, port and state for every change), and a seventh boot plays the recording back and must pass the same stage checks. A failing run keeps its log (and the recording) in the temp folder and names it |
| `integration_lockstep` | Needs `-Xbe`; takes about 10 minutes (11 on `win-x86-release`; ctest timeout 1900 s). Run it on an otherwise idle machine. Makes one warm `--userdata` snapshot (a normal 60 s boot of `new_game.txt`, which must reach the garage), then starts every deterministic run from its own copy of it: three runs of the script (`--deterministic --unpaced --run-for 120 --hash-log`, about 2 minutes each, 7,193 frames) must write identical hash logs on frames 1-4000; a `--record` run and the replay of its recording must both write the first run's hash log; a run compared with the first (`--hash-compare`) with `--poke 0x0022E58C=0x12345678@3000` must stop at frame 3000 in `game_globals` with exit code 3, and `tools/lockstep_diff.py` on the two frame-3000 dumps must name `0x0022E58C`; and a paced deterministic title run (60 s) must keep 59.94 fps +/- 5%. |
| `integration_audio` | Needs `-Xbe`; takes about 1.5 minutes (ctest timeout 400 s). Golden audio (spec M6 §1 criterion 4): a warm `--userdata` snapshot, then one deterministic unpaced run of `new_game.txt` (`--run-for 90 --mute --audio-dump`, the dump in the temp folder, deleted afterwards). The dump must be a 48 kHz stereo 16-bit WAV of 90 s; the title music must be louder than -40 dBFS from 40 s to 60 s (it measures about -17.7); and the RMS of each 500 ms window must be within 1.5 dB of `tests/golden/audio_envelope.txt`, which holds loudness numbers only. The test prints each differing window's measured value, so a mixer change meant to alter the sound can re-baseline the file deliberately. Deterministic runs give bit-identical dumps up to the end of the run (the last fraction of a second depends on when the host stops it) |
| `integration_render` | Needs `-Xbe`; takes about 1.5 minutes (ctest timeout 400 s). The golden frames of spec M5 §1 criterion 5: a warm `--userdata` snapshot (as for `integration_lockstep`), then one deterministic unpaced run of `new_game.txt` (`--run-for 90`) probing the frames listed in `tests/golden/render_hashes.txt` (the title over the attract demo's city, the attract demo, Corn in the GG's Garage and the first gameplay frame outside it). Each probe's dHash must be within a Hamming distance of 6 of its golden value, and no draw may be skipped for a reason other than `range`. The test prints each measured dHash, so a renderer change meant to alter a frame can re-baseline the file deliberately; the file holds hashes only, never an image |
| `integration_diff` | Needs `-Xbe`; takes about 17 minutes on the debug build (ctest timeout 3300 s). Spec M7 §1 criteria 2 and 5, M9 criterion 4, M11-D3 and M11-D8: a warm `--userdata` snapshot, then deterministic unpaced runs of `new_game.txt` from copies of it. The runs that compare hash logs all use `--stack-scrub`. A pristine run (`--replacements none --stack-scrub`) writes the reference hash log; a run with the real replacements (the RNG, the matrix stack, the math library, the heap, the CRT's `malloc` family, XAPI's virtual memory, and M12's areas) must match it on every frame, at least 4000 (`--hash-compare`, about 7,190 frames); an A/B run of every real replacement that is not lockstep-only (`--ab <all of them> --ab-every 64`, 60 virtual seconds; the test lists the lockstep-only rows, which the hash compare checks instead) must run to its end with comparisons of each one the run calls, and none of the 134 it never calls (`rng_next15`, ten matrix functions, fifteen of the math library and three of the heap, listed in `game/src/matrix/README.md`, `game/src/math/README.md` and `game/src/xapi/README.md`, and 105 of M12's areas: those no script reaches are in the areas' READMEs, and the rest only `save_game.txt` or `load_game.txt` reach); a run with `planted_rng_next_unit` in place of `rng_next_unit` and `--ab planted_rng_next_unit` must stop with exit code 5 at call 1; and `tools/bisect_replacements.py` over `rng_seed`, `rng_next15` and `planted_rng_next_unit` (scrubbed runs of 60 virtual seconds) must print `culprit: planted_rng_next_unit` |
| `integration_save` | Needs `-Xbe`; takes about 3 minutes (ctest timeout 700 s). Spec M8 §1 criteria 1 and 2, a save written by one run loads in another: a warm `--userdata` snapshot, then run A plays `tests/integration/inputs/save_game.txt` (`--deterministic --unpaced --run-for 100`) with saving unlocked by `--poke *0x0022FCE0+0x7F34=0x80000001@4700` and saves through the pause map; `U:\99271B32E8BB\JSRFDATA.SAV` (41,088 bytes) and `SaveMeta.xbx` must exist in its userdata. Run B starts from a copy of run A's userdata, plays `load_game.txt` (the title's Load Game) and must open `Media\Mission\mssn0197.bin`, which only a loaded game opens. Run B's character select renders its portrait into a render target and samples it (spec M8 criterion 2): its log must have a `d3d: color target ...` line and a `d3d: draws` line after it, no `d3d: draws` line anywhere in the run may report a skip other than `range`, and there must be no `TextureCache layout` warning (a linear texture bound as magenta) and no `draw_target` warning (a fixed-function stage 2 or 3 sampling a target). Neither run may trap or crash |
| `integration_recomp` | Needs `-Xbe` (a jsrf.exe built without it skips it). Spec M13 criterion 3: a warm `--userdata` snapshot, a pristine scrubbed run of `new_game.txt` (`--replacements none --stack-scrub`), a run with every function's translation on (`--recompiled all`, the decompiled rows on too) that must match its hash log past frame 4000, and an A/B run of the recompiled rows (`--ab recompiled --ab-every 64`, 60 virtual seconds) that must run to its end with over 100,000 comparisons and still match it |
| `integration_native` | Needs `-Xbe` and an x64 preset's `jsrf-native.exe` built with it (`JSRF_NATIVE_EXE`, or else `build/win-x64-debug`; skipped without one). Spec M14-D10, D11: a warm `--userdata` snapshot, then deterministic unpaced runs of `new_game.txt` with `--renderer null`, 60 virtual seconds each, in two pairings, `--replacements none` on both hosts and every decompiled function on both: the hybrid host with `--recompiled all`, and `jsrf-native` from a copy of the same snapshot with `--hash-compare` against it, which must match it on every frame (about 3,600) and reach the garage. Then spec M18's two committed routes, with every decompiled function on: `garage_free_roam.txt` (160 virtual seconds, at least 9,000 frames) and `rokkaku_stage.txt` (190, at least 11,000), compared the same way, with `jsrf-native` also logging the scene signature (`--scene-windows t3600-4400` and `t5500-6500`), so the comparison shows the instrument changes nothing and the stage's draws a frame must exceed free roam's. About 20 minutes on the debug builds |

## Repository layout

| Path | Contents |
|---|---|
| `host/` | The Windows hybrid host: XBE loader, patching, traps, fake Xbox kernel structures, boot, and the game patches, the one lockstep part that patches the game's x86 code (`host/lockstep/`) |
| `host_common/` | The host code `jsrf.exe` and `jsrf-native` share, built on every desktop preset: the command line, the log, the render loop and its frame stats, the XBE parser, the symbol tables, the input sources (live, script, recording), the boot's input and audio steps, and the lockstep machinery in `host_common/lockstep/` (token watchdog, per-frame hashes, hash log, `--poke` and `--dump-frame`) |
| `host_native/` | `jsrf-native` (spec M14-D9): its boot (`boot.cpp`) and its runtime (`runtime/`, built for every target, the Vita's included): the guest block, the guest-call hook and each thread's `Cpu`, the kernel thunk table's import ids, the overrides and their bridges, the decompiled functions' overrides and `game::kernel`'s services |
| `libs/` | Platform-agnostic libraries: `xmem` (guest memory: the Xbox's 32-bit addresses through one base), `xplat` (platform layer over SDL3, including gamepad and keyboard input, with per-OS files for Windows, POSIX and the PS Vita), `xkrnl` (the Xbox kernel), `xapi` (XAPI replacements: the XPP input functions over an input source the host chooses, memory-unit stubs, and `QueryPerformanceCounter`, which reports host time in the Xbox's 733.33 MHz units), `rhi` (the render interface: frame lists with textures, clears and self-contained draw records, the frame queue, the null backend, the SDL GPU backend with its fixed HLSL programs, including the register-combiner path, the OpenGL ES 2.0 backend with the same programs in GLSL ES (the PS Vita's renderer, also run on the PC with `--renderer gles2`), and the frame probe), `xgraphics` (texture swizzling and pixel formats), `xshader` (NV2A shaders: the vertex-program decoder and CPU interpreter, and the register-combiner CPU reference), `xd3d8` (Xbox Direct3D 8 replacements: the device, default state, draw state, textures, the vertex path, Clear/Swap into rhi frames, the 59.94 Hz vblank source), `xdsound` (DirectSound: buffers, play cursors, the effects image, and the mixer: Xbox ADPCM and PCM decoding, resampling, volume, 3D, the 10 ms mix clock and the device and WAV outputs) |
| `game/` | The decompiled game code: portable C++ in `game/src/` and `game/include/` (built for every target), the override lists in `game/overrides/` (one per area, spec M14-D11), and in `game/hybrid/` the x86-only table (`game::replacements()`, one table per area in `game/hybrid/src/rows/` that includes its list), convention bindings, A/B entries and footprints, and `game::orig` |
| `tools/` | The Ghidra export script, the symbol validator, `lockstep_diff.py`, `bisect_replacements.py`, `decomp_progress.py`, `decomp_frontier.py`, the static recompiler `recomp/` (with its format guard `format.cmake`), `shaderseed/` (prepares the Vita's shader cache on the PC), `gxmbank/` (the M17 offline shader bank builder), `dispatch_bench/` (a timing of the translation's dispatch lookup), `gxm_draw_bench/` (a timing of the native GXM renderer's per-draw work on the PC over a synthetic heavy frame, `--target gxm_draw_bench`) and `vitagl/` (the two patches `build_vitagl.sh` applies to vitaGL) |
| `apps/` | `vita_smoke`, the PS Vita smoke app (xplat and the GLES2 backend with no game code), which also builds for the desktop |
| `cmake/`, `scripts/` | The portable-only build and its cross toolchains, the PS Vita build (`cmake/vita_build.cmake`, `cmake/toolchains/vita.cmake`); `build.ps1`, `portable_check.sh`, `vita_build.sh` and `build_vitagl.sh` (the vitaGL archive the Vita build links) |
| `symbols/` | Committed symbol exports from Ghidra, plus hand-written overrides and notes |
| `tests/` | Unit and integration tests |
| `docs/superpowers/` | Specs, plans and notes |

Contributors and AI agents should read [AGENTS.md](AGENTS.md) first. It has the project rules, Ghidra workflow and toolchain details.

## Vita matrix batch optimization

The scalar matrix batch transform now avoids repeated NaN-payload handling for
finite results, while retaining the original rounding, exceptional result bits
and overlapping-memory order. It uses the same code qualified on the Vita and
measured in two actual JSRF runs. With the preceding collision-store change,
observed gameplay-update CPU time falls from 11.24 to 9.89–9.98 ms; this is a
local CPU measurement, not a whole-game FPS result. See the
[matrix implementation and tests](game/src/matrix/README.md) and the
[optimization guide](docs/optimizations.md) for qualification and limits.
