# AGENTS.md

Guidance for AI agents (and humans) working in this repository.

## What this project is

A native Windows port of *Jet Set Radio Future* (Xbox, NTSC-U, XDK 4134), with a path to other platforms later (GLES 2.0-class devices, PS Vita/GXM).

The approach is an **incremental hybrid**:
- A 32-bit Windows host (`jsrf.exe`) loads the original `default.xbe` at its original addresses and runs the original x86 code natively.
- Kernel imports and XDK library functions (D3D8, DSOUND, XAPILIB, XGRAPHC) are redirected to our own reimplementations. Until a replacement exists, they go to logging traps.
- Game functions are replaced one at a time with readable C++. Each replacement is verified against the original code with differential testing.
- Since M13, the route to other platforms is static recompilation with hand-written overrides (spec `docs/superpowers/specs/2026-10-07-m13-vita-port-design.md`): `tools/recomp/` translates every game function into portable C++ ahead of time, from the user's own XBE, and the decompiled functions, plus the hot paths written for the Cortex-A9, override the translation at their addresses. The hybrid host runs and A/Bs the translation against the original.

The design authority is the spec: `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md`. Implementation plans live in `docs/superpowers/plans/`. If code and spec disagree, the spec wins, and you fix whichever is wrong.

## Rules

1. **Everything stays human-readable.** Write code a person can follow without a debugger:
   - descriptive names, small functions, one responsibility per file;
   - no clever tricks where a plain loop or `if` would do.
2. **Comment anything non-obvious.** If a piece of code is more complex than it looks, add a short comment saying *what* is happening and *why*. This includes:
   - hand-encoded machine code
   - magic offsets and XOR keys
   - Xbox ABI quirks and calling conventions
   - bit tricks
   - ordering constraints

   Cite the source of each fact: the spec section, the Ghidra address, or the XDK structure name. Don't comment the obvious: `i++` needs no comment, a byte sequence `0x64 0x8B 0x05` does.
3. **Never commit game data.** The XBE, ISO, extracted media and save data are user-supplied at runtime. `symbols/` may hold only addresses, names, sizes and short instruction byte sequences used to verify patch sites.
4. **The spec is binding.** Exact values (addresses, offsets, keys, formats) come from the spec or from verified Ghidra facts. If you find a spec value is wrong, fix the spec in the same change and say so.
5. **Test first.** Write the failing test, watch it fail, implement, watch it pass. Tests must check real behavior. Build and test output must be warning-free.
6. **Keep `README.md` current.** It is the user-facing guide to building and running. Update it in the same change whenever any of these change:
   - build steps, prerequisites or presets;
   - command-line options or exit codes;
   - log output a user relies on;
   - what the current milestone does.

## Repository layout

```
libs/        platform-agnostic libraries (C++17): xmem (guest addresses: 32-bit Xbox addresses through one base), xplat (platform layer, SDL3 + per-OS files for Windows, POSIX and the PS Vita), xkrnl (kernel), xapi (XPP input replacements over xapi::InputSource, memory-unit stubs, QueryPerformanceCounter), rhi (render interface: frame lists; the SDL GPU backend with fixed HLSL programs, the OpenGL ES 2.0 backend with the same programs in GLSL ES 1.00 (the PS Vita's renderer, `--renderer gles2` on the PC), and the null backend), xgraphics (swizzle, pixel formats), xshader (NV2A shaders: vertex-program decoder and CPU interpreter, register-combiner CPU reference), xd3d8 (Direct3D 8: the front in src/, the back in back/, the `xd3d8_back` target, spec M18-D4), xdsound (DirectSound: buffers, the mixer, the mix clock, audio outputs)
game/        decompiled game code: the portable core (game/src, game/include: C++17, every target; one directory per area under game/src, such as xapi and crt (the XBE's heap and malloc), progress, media, text; game/src/common holds folded functions named for their shape; game/kernel.h the kernel services; game/include/game/recomp and game/src/recomp the recompiled code's runtime, spec M13) game/overrides (each area's decompiled functions as an override list, `<area>.inc`, which both hosts expand, spec M14-D11) and game/hybrid (x86 only: the replacement table as per-area tables in game/hybrid/src/rows that include the override lists, convention bindings, A/B entries and footprints, the exact x87 sequences, the kernel services' installation, game::orig, and recomp_rows.cpp, the recompiled rows' entry and calls out)
host/        Windows x86 hybrid host (C++20): XBE loader, patching, traps, fake KPCR, boot, the game patches (host/lockstep/, the one lockstep part that patches x86 code)
host_common/ the host code jsrf.exe and jsrf-native share (C++20, every desktop preset, spec M14-D9): CLI, log, render loop, frame stats, XBE parser, symbol tables, input sources (input/: live, script, recording), lockstep (lockstep/: hashes, hash log, pokes, dumps, watchdog, the CRI glue's services), the XDK policy and the --replacements rules (patch/), the boot's input and audio steps, FrameList recording (frame_record.h the file format, frame_recorder.h the recording backend, spec M17-D18); OS services behind platform.h (win32/, posix/)
host_native/ jsrf-native (spec M14-D9): the boot (boot.cpp) and its runtime (runtime/, every target, the Vita's included: the guest block, the guest-call hook and each thread's Cpu, the kernel thunk table's import ids, the overrides and their bridges, the decompiled functions' overrides and game::kernel's services), and frame_replay.cpp (--replay-dir, the FrameList replay, spec M17-D18)
tests/       doctest unit tests (tests/host/* and tests/game_hybrid/* only build on x86; tests/host_common/* on x86 and x64), integration tests, golden files
tools/       ghidra/ExportSymbols.java (the one Ghidra export script), validate_symbols.py, lockstep_diff.py (compares two --dump-frame folders), bisect_replacements.py (finds the replacement that makes a run diverge), decomp_progress.py (how much game code is decompiled), decomp_frontier.py (which game functions can be decompiled next, and what blocks the rest), recomp/ (the static recompiler, spec M13: Python over capstone, with its unit tests), shaderseed/ (the Vita's GLES2 shader cache records, prepared on the PC from --shader-identities and vitaGL's translator; README "Preparing the Vita's shader cache offline"), gxmbank/ (the M17 offline GXM shader bank: collects the --gxm-identities keys and the XBE's NV2A programs, compiles them with the pinned psp2cgc, verifies and packs the bank; README "The M17 offline shader bank"), dispatch_bench/ (a host-only timing of the translation's indirect-call lookup and call over the real table; `--target dispatch_bench`, not a test), bridge_bench/ (a host-only timing of a decompiled function's call from translated code, generic against compile-time bridge; `--target bridge_bench`, not a test), gxm_draw_bench/ (a host-only timing of the gxm renderer's per-draw work over a synthetic heavy frame; `--target gxm_draw_bench`, not a test), vitagl/ (the two patches scripts/build_vitagl.sh applies to vitaGL ed51b21)
cmake/       portable.cmake (the portable-only build, spec M9-D8), vita_build.cmake (the PS Vita build) and toolchains/ (ARMv7 compile check, ARMv7 Linux run under qemu-arm, AArch64, vita.cmake)
apps/        vita_smoke (the PS Vita smoke app: xplat and the GLES2 backend with no game code; it also builds for the desktop)
symbols/     committed Ghidra exports (CSV, LF, deterministic; calls.csv is the call graph and discovered_functions.csv the functions Ghidra never defined, spec M12-D1, D2) + hand-written redirect_overrides.csv, library_overrides.csv (the library of functions Ghidra left unnamed, spec M11-D5), game_patches.csv, gap_notes.md
external/    pinned git submodules (doctest, SDL3 at release-3.4.16)
docs/        superpowers/specs (design), superpowers/plans (implementation plans), superpowers/notes (binary facts, trap-loop records)
scripts/     build.ps1, portable_check.sh (WSL: the portable libraries with GCC, Clang, ARMv7, AArch64), vita_build.sh (WSL: the PS Vita build and its VPK), build_vitagl.sh (WSL: the vitaGL archive the Vita build links, spec M16-D14), live_keys_check.ps1 (injected-key check of the live keyboard input; needs an idle, unlocked desktop)
.claude/agents/, .codex/agents/   the shared agent definitions for Claude Code and Codex (see below)
```

Dependency direction: `game → xd3d8/xdsound/xapi → rhi/xshader/xgraphics/xkrnl → xplat`; the game core depends only on `xmem`, `game_hybrid` on the core and `xkrnl`, and `native_runtime` (host_native/runtime) on the core and `xkrnl`. Nothing in `libs/` may depend on `host/` or `host_common/`, and nothing in `host_common/` on `host/`; `rhi` does not depend on `xkrnl`, and `xshader` and `xgraphics` depend on nothing (pure C++, unit-tested on both presets).

## Working with Claude Code and Codex

Both tools work in this repository from the same instructions and follow the same process.

- **Instructions.** This file is the single source.
  - Codex reads `AGENTS.md` directly.
  - Claude Code reads `CLAUDE.md`, which only imports this file (`@AGENTS.md`).
  - Put every project rule here, never in `CLAUDE.md` or in a tool's own config.
- **Agent definitions.** Two agents are defined once for each tool:
  - `sdd-reviewer` reviews a diff, read-only. It does the final whole-branch review of every milestone.
  - `sdd-implementer` implements one task of a plan: test first, commits, a report file. It is kept for subagent-driven work, which is no longer the default (see "How work is organised").

  Claude Code's are `.claude/agents/*.md`, with model and effort in the frontmatter. Codex's are `.codex/agents/*.toml`, with reasoning effort and instructions. Change both together; each file names its twin.
- **What is committed.** Only those two `agents/` folders. Everything else under `.claude/` and `.codex/` (settings, permissions, session state) is per user and ignored, as is `.superpowers/`.
- **Ghidra MCP.** Each user configures the Ghidra MCP server in their own tool config, and no machine paths are committed. The server is the `bridge_mcp_ghidra.py` bridge that ships with the Ghidra MCP plugin.
  - Claude Code: `claude mcp add`, stored in `~/.claude.json`.
  - Codex: a `[mcp_servers.ghidra]` table in `~/.codex/config.toml`.

  Each client prefixes MCP tool names its own way (Claude Code shows `mcp__ghidra__run_ghidra_script`). Docs and plans that use a prefixed name mean that server's tool (`run_ghidra_script`, `decompile_function`, ...).
- **How work is organised.**
  1. A design is written as a spec in `docs/superpowers/specs/`.
  2. The spec gets an implementation plan in `docs/superpowers/plans/`.
  3. The plan is executed inline by the main session (since M4b Task 8; the user asked for speed). It works task by task: test first, implement, run the tests that matter, commit. There are no per-task implementer or reviewer subagents and no per-task fix rounds, so review your own diff honestly before each commit. While working, run targeted tests; run the full suite (both presets, real-game integration tests included) once before the milestone's pull request.
  4. Every milestone still ends with one whole-branch review by `sdd-reviewer` on the strongest model at the highest effort, before the pull request. Fix what it finds in one round, then merge. It may run in the background while the next milestone's spec is drafted.
  5. Decisions made while executing (rulings) go into a local ledger, `.superpowers/sdd/<plan-name>/progress.md`.
  6. Decompiling a whole source file may run in parallel batches (spec M12-D10). The main session splits the file by class with `tools/decomp_frontier.py --window <lo>-<hi> --strict --layers`, so that each batch closes on its own. Each batch is an `sdd-implementer` subagent in its own git worktree with a written brief (junction the worktree's `external/SDL` and `external/doctest` to a shared copy of the main checkout's, never to the main checkout itself, and pass git `-c diff.ignoreSubmodules=all` there; before removing such a worktree, unlink the junctions with `cmd /c rmdir`, because `git worktree remove --force` follows a junction and deletes the files it points to), and adds its own area (directory, header, tests, override list and table, README). The main session merges the batches, resolves the shared lists (the CMake lists, `rows.h`, `kAreas`, `game_overrides.cpp`'s includes, the table tests' counts) and the rows whose bytes now begin another's, then runs every-call A/B and the hash compare on the merged result.

  Anything another session or the other tool must know goes into the spec, the plan or `docs/superpowers/notes/`, never only into the ledger or a tool's private memory. M2 through M4b Task 7b ran subagent-driven (the superpowers `subagent-driven-development` skill, with mid-tier implementers and strongest-model reviewers). The per-task reviews caught real defects, which is why the final review stays.

## Building and testing

Always build through the script. It enters the Visual Studio developer shell for the right architecture. Run each preset in its **own** PowerShell process, because the dev-shell environment accumulates within one process.

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```

| Preset | What it builds |
|---|---|
| `win-x86-debug` | host + libs + all tests |
| `win-x86-release` | same, RelWithDebInfo |
| `win-x64-debug` | libs, `host_common`, `jsrf-native` (with `-Xbe`: the translation, spec M14) + host-independent tests |

- `-Xbe` sets `JSRF_XBE`. Tests that need the real XBE skip without it.
- `build.ps1` runs the whole ctest suite after building unless `-NoTest` is given; while working, build with `-NoTest` and run the tests that matter.
- The portable check (spec M9-D8) runs in WSL: `bash scripts/portable_check.sh`. It builds the portable libraries (`xmem`, `game`, `xshader`, `xgraphics`, and `xd3d8_sync`, the recorder's ring, handshake and boost) and their tests with GCC and Clang (warnings as errors) and runs them. It also compiles them for ARMv7 with VitaSDK's GCC; builds them for ARMv7 Linux and runs the tests under `qemu-arm -cpu cortex-a9` (the `armv7-qemu` step, `cmake/toolchains/armv7-linux-gnueabihf.cmake`) when `arm-linux-gnueabihf-g++` and `qemu-arm` are installed, which this machine's WSL lacks (README gives a Docker recipe for the step); and builds for AArch64 when `g++-aarch64-linux-gnu` is installed. Each missing toolchain is skipped with a line saying so. Run it before every milestone's pull request and after any change to those libraries.
- `jsrf-native` also builds on Linux with GCC and Clang (README, "jsrf-native"), from a translation a Windows build wrote (`-DJSRF_RECOMP_DIR`), and the Vita build (`scripts/vita_build.sh`) compiles the native host and libraries for ARMv7. Build both in WSL after a change to the native host, `host_common/` or the libraries under it.
- The PS Vita build runs in WSL: `bash scripts/vita_build.sh`. It needs VitaSDK at `/usr/local/vitasdk` (`VITASDK`) and `glslangValidator`. It checks the GLSL ES programs as GLSL ES 1.00, builds the platform libraries, kernel, game core and shared host services with warnings as errors, and packs `build/vita/jsrf_smoke.vpk` (`JSRF00001`). With `JSRF_RECOMP_DIR` it also builds the user's translation and native host, packing `build/vita/jsrf.vpk` (`JSRF00002`); that package contains game code and stays local (rule 3). Smoke rendering, cached programs, remote pad/touch input and timed exit have run on a devkit. Native CPU isolation and the full no-override null hash comparison pass; the default-override GLES2 route completes in Console Size mode with a textured garage image. Cold native programs compile on the 512 KiB launcher stack. Audible output, native live input and the cold/default hash/probe route remain pending; retain exact observations in the M15 device note. The native build captures verified SSE estimate tables from the host PC with g++ (or CXX_FOR_BUILD); use JSRF_SSE_ESTIMATE_PROFILE from the hash-reference PC when the build CPU differs. Run it after any change to the native host, platform libraries or GLSL programs. The production build is the repository alone (spec M16-D16): `bash scripts/build_vitagl.sh <out-dir> production` builds the vitaGL archive outside the repository, and `JSRF_VITAGL_LIBRARY=<out-dir>/libvitaGL.a` links it; `libs/rhi/cmake/vitagl_identity.cmake` decides from its SHA-256 or sidecar whether it gets direct compressed uploads and a verified shader cache, and stops a Razor archive in a Razor-off build (spec M16-D14). The Vita compiles the translation at `-Os` and turns the GLES2 state cache on by default (spec M16-D13, D15). The shader cache lives in `JSRF_VITA_SHADER_CACHE_DIR` under the namespace `JSRF_VITA_SHADER_CACHE_TAG`; a cold cache compiles for minutes and can trip the game's I/O timeouts, so a production install ships, seeds or warms it. Never add a private CMake overlay, hash pin or preboot probe to reach production behaviour; put the change in the repository with its tests. `tests/cmake/vita_package/` checks two isolated packages with the installed SDK in a fresh spaced build directory. `tests/cmake/vita_recomp_flags/` configures the repository with the Vita toolchain and the fixture translation and checks the translation's `-Os`, the state-cache default and jsrf-native's 64 KiB max page size (room for vita-elf-create's SCE data after the text segment). `tests/cmake/sse_estimates/` verifies captured estimates against hardware on an x86 PC. `tests/cmake/vita_context/`, `vita_sleep/`, `vita_exit/`, `vita_heap/`, `vita_upload_completion/` and `vita_threads/` (spec M18-D5's placed threads) compile actual Vita frontends against narrow SDK shims on a desktop; `recorder_tsan/` runs the D3D recorder's ring, handshake and boost stress tests under ThreadSanitizer in WSL (README "The portable check"); `vita_gxm/` is the libgxm recording shim for the M17 Vita core (plan Task 25): it declares the SDK subset the core uses (generated from the installed VitaSDK by `generate_shim.py`, checked against it by `check_sdk_agreement.py` in WSL), records every libgxm, SceDisplay, sysmem and sysmodule call, simulates notifications and the display queue, enforces the rules Sony's headers state, and its CMakeLists says how a task adds the code under test; `vitagl_identity/` checks the archive rule on host-built stand-in archives, and `gles2_state_cache/` the state cache's call sequences. Configure, build and run ctest separately for each.
- Use `_dupenv_s`, not `std::getenv`. MSVC warns about the latter under `/W4`, and output must stay warning-free.

## Opening in an IDE

Visual Studio 2022 and CLion both read `CMakePresets.json` directly, so there is no `.sln` to generate. Never commit IDE state (`.vs/`, `.idea/`, `CMakeUserPresets.json`); all four (including `cmake-build-*/`) are in `.gitignore`.

Each configure preset carries `architecture` and `toolset` fields with `"strategy": "external"`. They tell the IDE which compiler environment to set up (x86 target, 64-bit host tools), because an IDE does not enter the developer shell the way `scripts/build.ps1` does. Without them Visual Studio opens an x64 environment and the root `CMakeLists.txt` arch guard rejects `win-x86-*` ("preset expects x86 but the compiler targets x64"). `external` means CMake itself ignores both fields, so command-line builds through `build.ps1` behave exactly as before. The `microsoft.com/VisualStudioSettings/CMake/1.0` vendor block only keeps Visual Studio from hiding the presets when a WSL or remote target is selected.

**Visual Studio 2022**
1. File → Open → Folder… and pick the repo root.
2. Choose the `win-x86-debug` configure preset in the toolbar.
3. Build → Build All.
4. Select `jsrf.exe` as the startup item. Set its arguments through Debug → Debug and Launch Settings for jsrf. That creates a per-user `.vs/launch.vs.json`, which stays uncommitted. Put the arguments in the jsrf configuration (note the doubled backslashes, which JSON requires):
   ```json
   "args": [ "--xbe", "C:\\Users\\jaylo\\Desktop\\JSRF - Jet Set Radio Future (USA).xiso\\default.xbe" ]
   ```

**CLion**
1. File → Open… and pick the repo root.
2. Settings → Build, Execution, Deployment → Toolchains: add a Visual Studio toolchain, pick the **Visual Studio 2022 Community** install (CLion also detects the VS 2026 Build Tools; don't use that one), and set Architecture to **x86**.
3. Make that toolchain the one the `win-x86-debug` profile uses. CLion imports preset profiles read-only, so you cannot assign a toolchain to the profile in the CMake settings. It uses the preset's `jetbrains.com/clion` vendor `toolchain` key if there is one, and the **Default** toolchain otherwise. Pick one of:
   - Primary: move the x86 Visual Studio toolchain to the top of the Toolchains list, which makes it the Default. Then, in Settings → Build, Execution, Deployment → CMake, enable the `win-x86-debug` preset profile.
   - Alternative: create a per-user `CMakeUserPresets.json` in the repo root (gitignored, never commit it) that inherits the preset and names the toolchain. `<toolchain name>` is the name shown in the Toolchains list:
     ```json
     {
       "version": 6,
       "configurePresets": [
         { "name": "clion-x86-debug", "inherits": "win-x86-debug",
           "vendor": { "jetbrains.com/clion": { "toolchain": "<toolchain name>" } } }
       ]
     }
     ```
     Then enable the `clion-x86-debug` profile.
4. If CLion auto-created a non-preset profile (its build output goes to `cmake-build-*/`, which is gitignored), disable or delete it so only the preset profile remains.
5. Set the program arguments in the `jsrf` run configuration.

Notes:
- IDE builds use Visual Studio 2022's default toolset (14.38 on this machine; 14.44 also installed), while `build.ps1` uses the Build Tools install (MSVC 14.51). The code must build warning-free on all of them.
- The host is 32-bit only, so always use an x86 preset/toolchain for `jsrf`. `win-x64-debug` builds only the libraries and their tests.
- IDEs honour the preset's `binaryDir`, so Visual Studio, CLion and `build.ps1` all share `build/<preset>` while using different compilers and a different cmake. Switching between them forces a full reconfigure and rebuild. If you use more than one, give the IDE its own build directory with a per-user `CMakeUserPresets.json` (gitignored, never commit it). `/out/` is already ignored:
  ```json
  {
    "version": 6,
    "configurePresets": [
      { "name": "ide-x86-debug", "inherits": "win-x86-debug",
        "binaryDir": "${sourceDir}/out/build/${presetName}" }
    ]
  }
  ```
  Then choose `ide-x86-debug` in the IDE instead of `win-x86-debug`. (In CLion, combine this with the `vendor` key from the example above if you use the toolchain-by-name route.)

## Toolchain facts

- MSVC (Visual Studio 18 Build Tools), CMake ≥ 3.28, Ninja, doctest 2.4.11.
- The decompiled game code (`game`, `game_hybrid`) builds with `/O2` in every configuration, Debug included (spec M11-D9): it replaces optimized code on the game's real-time path, and unoptimized it dropped the debug build's title below the pacing floor. `game/CMakeLists.txt` swaps MSVC's Debug defaults for that directory only.
- `jsrf.exe` link flags (layout depends on them): `/BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO /SECTION:.text,ERW /SECTION:.arena,ERW`. Incremental linking is disabled in every configuration.
- `fxc` from the Windows SDK the developer shell selects (`WindowsSdkVerBinPath`) compiles `libs/rhi/src/sdlgpu/shaders/*.hlsl` to DXBC SM 5.1 at build time into the generated header `fixed_shaders.h` (spec M3b-D3). No compiled shader is committed. The SDL GPU device accepts DXBC only, which makes Direct3D 12 a run-time requirement.
- Line endings: LF everywhere (`.gitattributes`), CRLF only for `*.ps1`, `*.bat`, `*.cmd`. `symbols/*.csv` must be byte-identical across exports.

## Working with Ghidra

- The Ghidra project holds `default.xbe` at `/JSRF.XBOX`. It is reachable through the Ghidra MCP server; each user configures the server for their tool (see "Working with Claude Code and Codex").
- Script execution requires Ghidra to be started with `GHIDRA_MCP_ALLOW_SCRIPTS=1` in its environment. Setting the variable inside `ghidraRun.bat` does not work: `launch.bat` uses `start /I`, which drops it. Set it as a user environment variable instead.
- The MCP's `run_ghidra_script` only finds scripts in `C:\Users\jaylo\ghidra_scripts` and two other fixed directories. `tools/ghidra/ExportSymbols.java` is the source of truth, so copy it there before every run:
  ```bash
  cp "/c/Users/jaylo/JSRF Decompilation/tools/ghidra/ExportSymbols.java" /c/Users/jaylo/ghidra_scripts/ExportSymbols.java
  ```
- After any export, run `python tools/validate_symbols.py symbols`. It is also a ctest.
- The export also writes the call graph, `symbols/calls.csv` (every call, jump, virtual call, table entry and immediate that targets code), and `symbols/discovered_functions.csv`: the entry points that lie in no Ghidra function, with their extents (spec M12-D1, D2). Discovery is read-only, so those functions are not in the Ghidra project and Ghidra cannot decompile them; read them from the XBE with any disassembler at their address. Creating them in the project stays the user's choice.
- Renames in Ghidra follow spec §12.1:
  - use the real XDK name only when certain;
  - otherwise use a library prefix plus the Ghidra name (`xapi__FUN_00148023`, `crt__…`);
  - record every rename in `symbols/gap_notes.md`.
- Redirect decisions can be forced through `symbols/redirect_overrides.csv`. `redirect=yes` means "may be redirected" (spec M2-D2). What the host does with a `redirect=yes` function: registered replacement → JMP to it; XAPILIB outside the XPP section → runs natively; XPP, D3D8, DSOUND, XGRAPHC → trap. **Native-root rule:** the XBE entry (`0x00148023`) and the thread start routine (`0x00147FB4`) run natively, so every XDK function they reference must be `redirect=yes`.

## Implementing a kernel function or an XDK replacement

The workflow of the M2 trap loop (plan `docs/superpowers/plans/2026-10-01-m2-kernel-xapi-boot.md`, Task 12; the iteration record is `docs/superpowers/notes/2026-10-01-m2-trap-loop.md`):

1. Run `jsrf.exe` and read the `TRAP` line.
2. In Ghidra, check the function's callers: arguments pushed, the callee's `RET n` or register use, which structure fields are read. Write that evidence as a comment above the declaration.
3. Kernel function: write a failing test in `tests/xkrnl/` using Xbox-layout structures (`libs/xkrnl/include/xkrnl/xbox_types.h`, every structure with `static_assert`s), implement it in its family file under `libs/xkrnl/src/`, declare it in `functions.h` with `XBOXAPI` / `XFASTCALL` / `XCDECL`, and add an `implementation_entry` row in `implementations.cpp` (the registry checks the convention against `exports.cpp`). Exports take and give guest addresses (spec M14-D3):
   - a pointer parameter on the stack is `xmem::GuestPtr<T>` (a 4-byte stack argument, the same x86 ABI); one in a register (fastcall's ECX/EDX) is `xmem::GuestAddr`; a pointer result is `GuestAddr` (`PVOID`, 32 bits);
   - inside, convert at the edge (`.get()`, `xmem::host`) and keep host pointers in host-only state; a value the guest reads (a handle, a list link, an address in the KPCR) is a guest address;
   - a pool or arena block the guest can reach has an Xbox size, never `sizeof` of a host type: the guest record (a KPCR, a KTHREAD, an object body) is fixed, and the host state (`ThreadContext`, a `FileObject`'s strings and host file) lives on the host heap or in an `xkrnl::HostTable` (`xkrnl/host_table.h`) keyed by the record's guest address (spec M14-D4; `tests/xkrnl/test_pool_layout.cpp` checks the sizes);
   - routines the kernel calls go through `call_routine`, and host code passes its own routines as `host_routine` ids (spec M14-D5, D6);
   - host code that calls the kernel uses the host-side entry points where one exists (`delay_execution`, `allocate_virtual_memory`, `sha1`).

   The tests put every structure the kernel reads in guest memory through `tests/support/guest_block.h`: `g(&x)` for a value a call reads or writes, `f.block.object<T>()` for an object the kernel keeps, and `test_support::routine<&fn>()` for a routine. They run at a non-zero `xmem` base, above 4 GB on x64, where a stray host pointer stops the test.
4. XDK replacement (XPP input and memory-unit functions, `QueryPerformanceCounter`, D3D8, DSOUND): put it in its library under `libs/` and register it with a row in that library's table: `xapi::input_replacements()` (`libs/xapi/src/input.cpp`, 9 rows), `xapi::xpp_replacements()` (`libs/xapi/src/xpp.cpp`, memory units), `xapi::time_replacements()` (`libs/xapi/src/time.cpp`), `xd3d8::replacements()` (`libs/xd3d8/src/replacements.cpp`) or `xdsound::replacements()` (`libs/xdsound/src/replacements.cpp`). Test it in `tests/<library>/` (`tests/xapi/`, `tests/xd3d8/`, `tests/xdsound/`). The xapi, D3D8 and DSOUND tables each have an exact-table test (`tests/xapi/test_xinput.cpp`: 9 rows; `tests/xapi/test_xpp.cpp`: 2 rows; `tests/xd3d8/test_replacements.cpp`: 92 rows; `tests/xdsound/test_replacements.cpp`: 50 rows); extend it with every new row. A replacement takes and gives guest addresses like a kernel export (spec M14-D3): a pointer parameter is `xmem::GuestPtr<T>`, an out-parameter that receives a pointer (`T**`, `void**`) is a `GuestPtr<xmem::GuestAddr>` slot, an object or handle the game holds is the `GuestAddr` of a fixed-size guest record whose host state is in an `xkrnl::HostTable` (spec M14-D4), and the tests pass guest memory through the guest block. The D3D shadow globals (`0x0019DCE0`-`0x0019E340`) are written only through `xd3d8::detail::shadows()`, with the slot and dirty bits the original writes (`docs/superpowers/notes/2026-10-02-m3a-surface.md` §2.2). Make sure the function's `xdk.csv` row says `redirect=yes`: the host refuses to boot when a registration matches no `redirect=yes` row. Set the calling convention on the function in Ghidra and re-export, so `xdk.csv`'s `callconv` column matches the registry entry; the host refuses to patch a registered function whose `xdk.csv` convention differs.
5. An XDK function the game calls may run natively instead of being replaced, through a `redirect=no` row in `symbols/redirect_overrides.csv`, only when Ghidra shows it is pure CPU code: no GPU MMIO (`0xFD000000+`), no push buffer, no device state that exists only after `CreateDevice` (the M2 criterion for functions called before it), and no callee that would trap (kernel imports are fine). Put the Ghidra evidence in the row's `reason` column and list the function in `symbols/gap_notes.md`. M2 capped these overrides at 8; M3a plan ruling P3 lifted the cap for D3D8, DSOUND and XGRAPHC functions (spec M3a-D4 and M3a-D7), and there are 25 now (M11 added XGCompressRect's seven DXT internals).
6. Unsupported flags or information classes inside an implemented function return `STATUS_NOT_IMPLEMENTED` and call `detail::warn_once` (spec M2-D7).
7. Run the boot five times (the integration test does, against `tests/golden/title_path.txt`), run both presets, commit.

Kernel rules that are easy to break:
- Lock order: the dispatch lock (raising to DISPATCH_LEVEL), then the timer-queue lock, then the dispatcher lock. Never call guest code while holding the dispatcher lock. Never take the dispatcher lock recursively.
- Every address the kernel hands out to the guest (kernel objects, fake KPCRs, TLS areas, data exports, pool, virtual memory, contiguous memory) comes from the guest arena (`GuestArena`, spec M4b-D2, M14-D1): 128 MB at `0x02000000` in every mode, so guest memory is one block from 0 to `0x0A000000` (the XBE image, then the arena) on every host. In `jsrf.exe` the arena and the kernel-state slot after it (`0x0A000000`) are the `.arena` image section (`host/reserve.asm`), because the Windows loader maps its stack, heap and NLS files right after the image before `main()` runs; that memory is committed already, so the arena commits and decommits by zeroing pages and changing their protection (`ArenaBacking::Committed`). The low pool is its first 32 MB. In normal mode a guest thread's stack comes from `xplat_thread_create`; in deterministic mode guest code runs on an arena stack block (spec M4b-D13). The arena lock is a leaf: take no other lock while holding it (xdsound takes it under its API lock, when `dsound.cpp` allocates pool and contiguous memory).
- `xdsound`'s API lock (`libs/xdsound/src/lock.h`) is taken only before its mixer lock (`mix_engine.h`); the mixer lock and `rhi`'s `FrameQueue` lock are leaves: take no other lock while holding one. Never call guest code under either `xdsound` lock, and never take the API lock in the mix clock's DPC. The original's DSOUND critical section (`0x001BA050`) is recursive and `std::mutex` is not, so a guest callback that re-entered `xdsound` would deadlock.
- The vblank callback runs under the dispatch lock at DISPATCH_LEVEL on the timer/DPC thread (`libs/xd3d8/src/vblank.cpp`); in deterministic mode it runs on the token holder when the clock moves, through `call_guest`. It must not wait, and anything it calls must not take a lock that a thread holding the dispatch lock could be waiting for. `VblankSource::stop()` cancels at DISPATCH_LEVEL for the same reason.
- A thread can suspend itself (`NtSuspendThread` on its own handle sleeps until `NtResumeThread` brings the count to 0: CRI's server loop does this). Suspending another thread that is running returns `STATUS_NOT_IMPLEMENTED` until a later milestone adds an in-kernel handshake (spec M3a-R4).
- Thread placement (spec M18-D5, `host_common/thread_layout.{h,cpp}`): the PS Vita's scheduler never time-slices, priorities 64-127 are per-CPU queues (pin such a thread to one CPU) and 128-191 one common queue, and a running thread's CPUs cannot change. Under `--thread-layout m18` the game thread (start routine `0x00147FB4`; 96 at Xbox NORMAL, 80 HIGH, 64 TIME_CRITICAL, 120 LOW) and the render thread (96) are pinned to CPU0 and CPU1 (`--game-cpu`), the timer/DPC thread (112) to CPU2 with libgxm's display queue, and everything else is in the common queue: other guests 129/140/160/180, tick 160, SDL audio 159, the D3D recorder 191 (128 while boosted). xkrnl creates its threads through the host's placement policy (`xkrnl/thread_layout.h`; none under `default`, which keeps the pre-M18 creation) and keeps each thread's Xbox increment for the guest; a thread xplat did not create places itself (`xplat_thread_set_own_placement`). On the Vita the render loop runs on a thread `main` creates (`host_native/vita/render_thread.cpp`), never on the process main thread, whose CPUs are fixed at link time; desktops keep it on the main thread and place nothing.
- No library includes `<windows.h>` outside its OS-specific source directory (`libs/xkrnl/src/x86/`, `libs/xplat/src/win32/`), and the kernel's constant headers (`status.h`, `mm_constants.h`, `io_constants.h`) must never meet it: it defines the same names as macros.

Rendering rules (M3b; spec `docs/superpowers/specs/2026-10-03-m3b-first-pixels-design.md`):
- A draw xd3d8 cannot render is skipped with a `SkipReason` counter and a `warn_once` naming the cause, never silently (spec M3b-D9). The integration test allows only `range` skips at the title; a new reason there is a bug to fix, not a reason to add.
- Xbox render-state and texture-stage values are NV2A GL enums, numbered as this binary indexes `D3D_g_RenderState` (`docs/superpowers/notes/2026-10-04-m3b-facts.md` §5, §7). Do not take numbers from Cxbx's `X_D3DRS_*`, which is a different numbering.
- The game writes the `D3D_g_RenderState` slot of every simple state itself after `SetRenderState_Simple`, so the draw snapshot reads the slots (facts note §11); never derive state from the recorded (method, value) pairs.
- Every NV2A rule the `xshader` interpreter follows (dual issue, `rcc`/`rsq` clamps, `0 × anything`, relative-address bounds, `r12` = `oPos`) is cited from the facts note §4 in the source and has a unit test.
- Vertex programs run on a pool of worker threads (`VertexWorkers`, `libs/xd3d8/back/include/xd3d8_back/vertex_workers.h`: min(4, logical CPUs − 1) workers besides the recording thread). The recording thread (the one that runs the Direct3D recorder's packets, below) splits one draw's vertices into parts, takes part itself and waits until every part is done, so no worker outlives the draw. Hence, while a draw runs: the programs and the constant registers are read-only, each part writes only its own vertices' results (arena slots reserved before the split), and per-thread scratch is indexed by the part's `thread` number. Workers only read the draw's vertex bytes through its view (direct inside the call, or the packet's staged copy; spec M18-D4.2); they never write guest memory and never call guest or kernel code (no `warn_once`). Never call `run()` from any thread but the recording thread. The output must stay bit-identical to a run with no workers.
- The Direct3D recorder (spec M18-D4, `docs/superpowers/specs/2026-10-18-m18-game-thread-design.md`) splits `xd3d8` in two. The **front** (`libs/xd3d8/src`, on the thread that calls Direct3D) decides; the **back** (`libs/xd3d8/back`, CMake target `xd3d8_back`) produces. The front makes every decision the code made before the split, at the point it made it: every skip and its `DrawStats`, the draw's vertex range, the snapshot compare, the pipeline and its unmapped flag, the pixel key, the texture and render-target bookkeeping, when a frame opens and which target each pass draws to. The back makes every `rhi::FrameList` call in the old order. Each piece of state has the one owner spec M18-D4.1's table names; change the table with the code.
  - Each entry runs its front part and hands its back part over as a packet (`xd3d8_back/packets.h`): plain values, and views (a host pointer and a size) of the bytes its production reads. A packet is self-contained: it names a host object only when that object never changes and outlives the packet (a `VertexShaderState`, retired through a Retire packet; a texture level's immutable buffer, spec M18-D4.4). Never put a pointer into front state or guest memory in a packet body; give the packet a view, which `deferred` and `thread` mode stage. `--d3d-recorder deferred` runs every packet a frame late, and an identity run (hash log and `--frame-digest-log` equal to `inline`'s) catches a packet that is not self-contained; the planted test in `tests/xd3d8/test_recorder_modes.cpp` proves it.
  - `xd3d8_back` includes rhi's, xshader's, xplat's and its own headers only: `back/src/include_fence.cpp` fails the build when xmem's, xkrnl's or the front's headers are reachable (ctest `xd3d8_back_fence`). The back reads no guest memory and no shadows, calls no kernel function and writes nothing the game can read. It logs through `BackLog`: straight to `xkrnl` while it runs on the front's thread (`inline`, `deferred`), and through `BackMessages` (a fixed once-set and ring the front empties) on its own thread.
  - Every `xd3d8` entry except the vblank wait and the raster status starts with `detail::check_front_entry()`; a new entry adds it, and its row's class (`replacement_class`: front only, or front plus packet) in the exact-table test. Front state has no lock, so the `d3d recorder faults:` line's foreign entries must stay 0.
  - Once the back has its own thread (plan Task T4), it takes no lock another thread takes except the `FrameQueue`'s, and that one only inside acquire and push, boosted (spec M18-D4.6).
- Frame-probe images (`--probe-dir`) show game art: write them only to a folder outside the repository and never commit them (AGENTS rule 3). Notes describe what a frame shows in words. FrameList recordings (`--record-frames`, spec M17-D18) hold the game's textures, vertices and colour: the options refuse a folder inside the repository, and the tests use synthetic frame lists only.
- Vita recording storage is acquired through the shared `FrameQueue`, with three initial fresh acquisitions followed by recycled-storage waits (M15 memory note). Readiness includes clear-only frames with no arena. Waits release the leaf queue lock; never acquire a recording from a DPC. Desktop acquisition stays nonblocking. Producer/consumer calls must finish before queue destruction; the native Vita exit terminates the process. Preserve texture-resource forwarding when frames drop, the fixed guest/heap budgets and the unchanged ten-second token watchdog. The Vita's three recordings are fixed in size (`rhi::FrameReservation`, `host_native/vita/budget.h`, 2026-10-17 note `docs/superpowers/notes/2026-10-17-arena-fragmentation.md`): each reserves its arena and draw vector when first acquired, a returned or dropped recording waits in the queue's spare list and is never freed, and a dropped frame's target passes move only into room the receiving frame already has (newest first; the rest are discarded and counted, texture commands always move). Never free and reallocate a recording's arena on the Vita; a frame beyond its reservation grows as before and is counted in the `rhi arena:` log line.
- Direct compressed uploads (spec M16-D14; `libs/rhi/src/gles2/vita_compressed_uploader.*`): with a `TEXTURE_UPLOADS_SPEEDHACK` vitaGL archive the GPU reads a compressed level's source after `glCompressedTexImage2D` returns, so the uploader owns a GPU-readable copy and frees it only after a barrier whose drain (`UploadCompletion::wait`, the Vita's one-pixel `vglReadPixels` in `vita_upload_completion.cpp`) has returned. Keep the order: error check, `glFinish`, error check, drain, error check before the call; error check after it; a drain-only barrier before the free. A source whose upload failed after the copy stays quarantined until a later barrier succeeds, and is never freed by a destructor alone. The texture store keeps the first failure as its sticky `upload_error_` (`texture <id> mip <n>: <reason>`): a later success must not clear it, and the backend's `execute()` fails with it. There is no RGBA fallback; a texture the transfer cannot take (a level under 4 pixels on a side, more than 13 levels, a side over 4096) is refused when it is created. Only an archive the identity rule recognises (`vitagl_identity.cmake`) turns this path on; change the rule and its `tests/cmake/vitagl_identity/` cases together.
- Render targets (M8; spec `docs/superpowers/specs/2026-10-06-m8-playable-design.md` M8-D3): a surface other than the back buffer is an rhi pass on a color target texture (RGBA8, whatever its D3D format) and, at the same size, a depth target texture, keyed by the surface's memory (`libs/xd3d8/src/render_targets.*`). Every pass begins on the bound target (`frame()`, `retarget()`), and draws convert to clip space with the bound target's size (`target_size`). A texture whose memory is a target's binds that target, and a stage that samples it has its coordinates divided by the target's size: the NV2A addresses linear textures in texels. Target ids come from the texture cache's counter. A target's textures are destroyed when the memory under them is freed (`destroy_resource`). CPU reads of a target's memory see the guest bytes, not what the GPU drew.

Shader rules (M5; spec `docs/superpowers/specs/2026-10-05-m5-shaders-design.md`):
- Pixel shaders retain the uniform-driven GPU interpreter (M5-D1) and CPU reference. M16-D2 permits direct specialized GLSL ES combiner variants on GLES2, with complete structural keys, numeric uniforms, measured program budgets, completion before resource release and explicit generic fallback. Never compile HLSL per game shader at run time; SDL GPU retains the interpreter.
- Every combiner rule (input and output mappings, dot products, mux, sum, clamps, R0.a's start, the final combiner, the fixed-function default when the definition's final combiner is zero, the texture modes and BUMPENVMAP) is written once in the spec (§2.1, with the deviations from xemu in §2.2) and implemented three times: in `xshader::combiner`, the CPU reference, in `fixed.ps.hlsl` (SDL GPU) and in `libs/rhi/src/gles2/shaders/` (GLSL ES 1.00, the GLES2 backend). A change goes into the reference and its unit tests first, then into both shaders. The GPU test in `tests/rhi/test_sdlgpu.cpp` runs every scene on both backends and keeps each within 2/255 of the reference. The GLSL avoids the names vitaGL's GLSL-to-Cg translator rewrites (`s`, `t`, `st`, `sampler`, `matrix`) and Cg keywords, and keeps no mutable globals and no non-ASCII characters.
- vitaGL departs from OpenGL ES 2.0 in ways the desktop tests cannot see (`libs/rhi/src/gles2/gl_driver.h`, `docs/superpowers/notes/2026-10-07-gles2-vita-notes.md` §2): look uniforms up by bare names, never `name[0]`; treat only -1 as a missing location (its locations are negated pointers); call nothing it refuses (`glPixelStorei` alignments, `glDisable(GL_DITHER)`) without a `DriverTraits` guard, since its `glGetError` hands a stale error to the next check. Check a new GL call against the disassembly of VitaSDK's `libvitaGL.a` and record what it does in the note.
- The combiner configuration is read from `D3D_g_RenderState[0..56]`, PSTEXTUREMODES (117) and the stage states, never from the shader record (M5-D3): `SetPixelShaderConstant` updates those slots. Texture-stage slots 24 and 25 are BUMPENVMAT11 and BUMPENVMAT10, in that order.
- `tests/golden/render_hashes.txt` holds dHashes only, never an image (M5-D6). A renderer change that is meant to alter a golden frame re-baselines it on purpose, from the hash `integration_render` prints, and says so in the commit.
- The frame queue never drops a frame listed in `--probe-frames` (M5-D8); a test may rely on a probe being exactly its frame.

Audio rules (M6; spec `docs/superpowers/specs/2026-10-05-m6-audio-design.md`):
- The mixer core (`libs/xdsound/src/mixer.*`, `adpcm.*`, `spatial.*`) is pure C++ with unit tests; the API layer publishes each buffer's state to it after every change and withdraws a voice before its memory is freed.
- The mix clock is a kernel timer whose DPC renders the audio since its last tick (M6-D2). It runs whenever the host set outputs, even muted, so runs with and without sound have the same kernel timers. It reads guest memory and writes host memory only: the mixer is never guest-visible (M6-D9), and the play cursors the game reads stay clock-based. A tick allocates nothing (M6-D2, `mix_until` renders into storage `set_outputs` sized); `tests/xdsound/test_mix_engine.cpp` counts its allocations.
- A stream (a buffer created with its own memory, which the game refills: CRI, the game's streamer) is read 30 ms ahead of its play cursor, because the game refills the region the cursor just passed; a sound-bank buffer (`SetBufferData`) is read at its cursor (M6-D3). A 2D buffer starts with 600 mB of headroom (M6-D6).
- Audio dumps (`--audio-dump`) hold the game's sound: write them only outside the repository. `tests/golden/audio_envelope.txt` holds loudness numbers only; a mixer change meant to alter the sound re-baselines it on purpose and says so in the commit.

Input rules (M4a; spec `docs/superpowers/specs/2026-10-05-m4a-input-design.md`):
- The XPP input functions never know where input comes from: they call `xapi::InputSource`, which the host sets once before the game starts (`LiveInput`, `ScriptInput`, or a `RecordingInput` around either).
- SDL gamepad and keyboard calls stay on the main thread (`xplat_pump_events`); the game's thread reads xplat's per-port snapshot under its mutex (M4a-D7). The last rumble request per port is applied by the next pump.
- Scripts are keyed by the per-port `XInputGetState` poll index (M4a-D4), not by frames. A script or recording holds only button timings, so it may be committed; recordings of a whole session belong outside the repository.
- The keyboard map is M4a-D5 with White/Black on Left/Right Shift (plan ruling R1); change README's key table with it.

Lockstep rules (M4b; spec `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md`):
- Deterministic mode (`--deterministic`) must stay a function of the input. One guest thread runs at a time, and only while it holds the run token (M4b-D5); time comes only from the kernel's virtual clock (M4b-D4); I/O completes inside the call (M4b-D7). Never let host time, host scheduling or a host address reach a guest-visible value in that mode: read `xkrnl::virtual_clock_now_ns()`, not the host clock.
- Guest and host code run on separate stacks in deterministic mode (M4b-D13). A host function the guest calls must be reached through a patched entry (a kernel thunk slot, an XDK registration, a `symbols/game_patches.csv` row), because boot routes those through the stack-switching stub. Host code that calls a guest routine calls `xkrnl::call_routine` (spec M14-D6), which runs a host routine id directly and anything else through the guest-call hook: on the hybrid host that is `call_guest`, which switches stacks when `xkrnl::on_guest_thread_stacks()` is true (see `vblank.cpp`, `ke_timer_dpc.cpp`, `io_apc.cpp`). `RtlRaiseException` and `RtlUnwind` stay direct.
- A spin between guest threads with no kernel call cannot be serialised by the token. Replace it with a byte-checked game patch (M4b-D6) and cite the Ghidra evidence.
- The hashed regions and their exclusions are spec M4b-D8. A divergence is fixed at its source; never exclude game-logic memory to hide one (M4b-R5). Find it with `--dump-frame` and `tools/lockstep_diff.py`.
- Hash logs are comparable only between runs of the same `jsrf.exe` build from the same warm `Z:` cache (the header's `host-sha1` and `zcache` fields); `integration_lockstep` checks criteria 1-3 and 5.

## Decompiling game code

The workflow of specs M7, M9, M10, M11 and M12 (`docs/superpowers/specs/2026-10-05-m7-diff-test-design.md`, `2026-10-06-m9-portable-game-code-design.md`, `2026-10-06-m10-math-library-design.md`, `2026-10-06-m11-heap-design.md`, `2026-10-06-m12-progress-design.md`). The worked examples are `game/src/rng.cpp`, `game/src/matrix/` (MMATRIX), `game/src/math/` (the math library), `game/src/xapi/` with `game/src/crt/` (the heap and the CRT's `malloc` family, which call the kernel), and `game/src/progress/` (a game class: an Xbox-layout struct and its methods).

Decompiled code is ISA-agnostic C++ (M9-D1): every function written by hand is portable when it is written. Since M13 the native builds (x86-64, AArch64, ARMv7/Vita) do not wait for 100%: they run the static translation of every function (see Recompiling game code), and each decompiled function overrides its translation (spec M13-D9, moved to M14).

1. **Read it in Ghidra** (read-only). Read the function and its callers:
   - the convention: stack cleanup by `RET n`, `this` in ECX, fastcall's ECX/EDX, floats on the stack;
   - the return: EAX, EDX:EAX, or ST0 for a float;
   - every global it reads or writes;
   - every memory it writes outside the globals: through a pointer, or into the heap.

   Check the callers for registers they read after the call that the convention does not define. EAX, ECX and EDX are safe: the game was built with whole-program optimization, so callers keep values there across calls to functions that leave them alone, and every row's entry gives the caller back ECX and EDX, and EAX when the row's result is not in it (M12-D13). Anything else a caller reads after the call (EBX, ESI, EDI or EBP changed by a hand-written original, flags, or a result in a register the convention does not use) cannot be reproduced by a binding: that function waits.
2. **Decompile bottom-up** (M9-D4). Decompile a function only when every function it calls is already portable: decompiled game code, a library replacement, or a C library function. The core never calls the original. Indirect calls to code that is not decompiled wait for the address-to-function registry.
   - `python tools/decomp_frontier.py` (spec M12-D3) lists the functions that are closable now, from `symbols/calls.csv` and the override lists. `--layers` gives the bottom-up layers, `--window <lo>-<hi>` one area, `--strict` only what that window closes without code outside it, and `--blockers` what keeps each other function waiting. Its output, not a survey's estimate, decides what a plan may take.
   - A function whose inputs arrive in EAX, EBX, ESI, EDI or EBP has no binding yet (M12-D12): it stays original, and its callers wait with it.
   - An MSVC C++ exception frame (`push -1; push handler; mov fs:[0], esp`) is not decompiled (M12-D7), and a path to a throw calls `game::unreachable`. Code whose `catch` runs waits until C++ exceptions are mapped.
   - A kernel call goes through `game::kernel` (`game/kernel.h`, M11-D2): one table of services (virtual memory, critical sections, the last error) that `game_hybrid` fills at boot with `xkrnl`'s functions and unit tests fill with a fake (`tests/game/kernel_fake.h`). Keep the original's order of calls: entering a critical section is a run-token preemption point in deterministic mode.
   - A CRT helper the game calls has one portable form (M11-D6):

     | CRT helper | Portable form |
     |---|---|
     | `_ftol` (ST0 → EDX:EAX, truncating) | `game::truncate_to_int64(double)`; a caller that reads only EAX takes `uint32_t(...)` of it |
     | `floor`, `ceil` (0x0017C61D, 0x0017C54F) | `std::floor`, `std::ceil` on the double |
     | `memmove`, `memcpy`, `memset`, `strlen`, `strncpy`, `strstr`, `strchr`, `tolower` | the `<cstring>`/`<cctype>` function on the guest bytes, through `xmem::host` |
     | `malloc`, `free`, `_calloc_crt`, `realloc` | `game::crt::malloc`, `free`, `calloc_crt`, `realloc` (`game/src/crt/malloc.h`), with guest addresses |
     | `_atol` (0x0017C6EB) | `game::crt::atol` (`game/src/crt/atol.h`, spec M12-D11), with a guest address |

     `sprintf`/`vsprintf` and C++ exception handling are not mapped yet; a function that needs them waits.
   - A path the survey shows is dead in this binary is not decompiled: the C++ tests the condition that would enter it and calls `game::unreachable("<what>, <evidence>")`, which logs and stops with exit code 6 (M11-D4).
3. **Write portable C++17** in `game/src/<area>/` (the core, target `game`):
   - no calling-convention keyword, no inline asm, no `<windows.h>`;
   - no intrinsics outside `game/include/game/float4.h`;
   - reach globals through `game::global<T>(address)` (`game/global.h`) and guest memory through `xmem` (`libs/xmem`);
   - pointer fields of Xbox-layout structures are `xmem::GuestPtr<T>` or `xmem::GuestAddr`, with `static_assert`s on size and offsets; parameters and locals are host pointers;
   - a game class is an Xbox-layout struct in its area's header (M12-D8): each field named for what the code does with it, every field no decompiled code touches a padding array (`uint8_t unknown_0x0124[0x10]`), every used offset asserted, and the size asserted when a constructor or an allocation shows it;
   - methods are free functions `name(Self* self, ...)` in the area's namespace; a function the linker folded for unrelated classes (`mov eax,[ecx+4]; ret`) is named for its shape and lives in `game/src/common/`;
   - return the original's whole EAX: a function that returns a masked or zero-extended value returns `uint32_t`, not `bool`, unless every caller reads only AL;
   - cite each address, constant and ordering subtlety from the disassembly in a comment.
4. **Floating point** (M9-D6) must reproduce the original bit for bit:
   - keep the original's order of operations lane by lane;
   - packed SSE goes through `Float4`;
   - x87 code runs at 53-bit precision (the CRT's `_controlfp(_PC_53)`, 0x0017DB1E): a value kept on the x87 stack is a `double`, and one stored as a dword is a `float`;
   - write `minss`/`maxss` as the ternary in operand order;
   - the build forbids FMA contraction and fast-math (and uses `/fp:strict` on MSVC x86, whose `/fp:precise` keeps float expressions on the x87). Do not work around that.

   The seams of spec M10:
   - `rcpss` and `rsqrtss` go through `game::reciprocal_estimate` and `game::rsqrt_estimate`, or the `Float4` members. They are the target's fastest estimate, held to x86's accuracy, and exact on the hybrid host (M10-D1).
   - Conversions to integers go through `game::round_to_int32` and `game::truncate_to_int32` (`game/convert.h`). Never a cast, which is undefined out of range (M10-D3).
   - x87 transcendental sequences go through `game::x87` (`game/x87.h`). Each has a portable body, plus an exact body in `game/hybrid/src/x87_exact.cpp` that the host installs at boot (M10-D2). A new sequence adds one of each.
   - Comparisons keep the original's unordered outcome (M10-D4). After COMISS or UCOMISS a, b:
     - `ja` or `cmova` → `a > b`;
     - `jae` → `a >= b`;
     - `jb` → `!(a >= b)`;
     - `jbe` → `!(a > b)`;
     - `je` → `!(a < b || a > b)`;
     - `jne` → `a < b || a > b`.

     An x87 FCOM is mapped by the condition bits that its `test ah` reads.
   - An x87 result is returned as what the original leaves in ST0 (M10-D6): `float` when it ends with FLD of a stored float, `double` when the value is unrounded. A result the original also stores in a game global (0x00264BB4, 0x00264B80) is stored there too.
   - Arithmetic follows SSE's NaN rule after every operation (M15-D13: `Float4`, `sse_add`, `sse_subtract`, `sse_multiply`). The one exception is the fast path of spec M18-D8 (`game/include/game/float4.h`): an expression of adds, subtracts and multiplies computed with `Float4Unchecked` or plain `float`, its stored values tested for NaN once, and computed again with the rule on a NaN, from the same inputs. Write such a function as a template on the unchecked type (`game/src/matrix/fast_path.h`, `game/src/math/vector_fast_path.h`, internal linkage so GCC still inlines it) and test it with the poisoned types in `tests/game/test_matrix_fast_path.cpp` and `test_math_vector.cpp`, which fail on every target when a recomputation is missing. A fast path is kept only by pass rule 3 on the device (spec M18-D8).
5. **Write unit tests** in `tests/game/` against hand-worked values, on a `test_support::GuestMemory` buffer (`tests/game/guest_memory.h`, at a non-zero base). Choose values where a different grouping of the arithmetic would round differently (`tests/game/test_matrix_transform.cpp`). These tests run on x86, x64, Linux GCC and Clang, and compile for ARM.
6. **Add the row** to its area's override list, `game/overrides/<area>.inc` (M12-D9, M14-D11): one `JSRF_ROW(convention, address, function, bytes, footprint, lockstep_only_reason)` per function, which both hosts expand. The hybrid host's table (`game/hybrid/src/rows/<area>.cpp`, which includes the list) makes it a replacement; `jsrf-native` (`host_native/runtime/game_overrides.cpp`) makes it an override of the translation. A new area gets its list, a table that includes it (declared in `rows/rows.h`, in `kAreas` in `game/hybrid/src/replacements.cpp` and in `game/hybrid/CMakeLists.txt`), its list's `#include` in `game_overrides.cpp` (and its headers there), and its count in the table tests (`tests/game_hybrid/test_replacements.cpp`, and the total in `tests/native/test_guest_calls.cpp`):
   - The convention is `CDECL`, `FASTCALL` or `STDCALL` for those originals (the hybrid host binds a portable function to it, M9-D3), `THISCALL` for a `__thiscall` method with stack arguments (M12-D4), and `FASTCALL` for `f(Self* self)` of one without. A planted row (`JSRF_REPLACE_PLANTED`) stays in the hybrid host's table, outside the list.
   - The bytes are the original's own, up to the first byte no other row starts with, and at least the 5 a JMP overwrites. Then a wrong address fails both hosts' check. The table test fails when one row's bytes begin another's. A function shorter than 5 bytes takes its row's bytes from the alignment padding after it (`90`, `CC`, or `EB xx` with its filler; M12-D5), which the table test checks against the function's size.
   - The footprint (or `nullptr`) is required when the function writes memory outside the game globals or takes a pointer (M9-D7). Footprints live in `game/hybrid/src/`; the templates in `footprints.h` (`object_at_ecx<Size>`, `bytes_at_ecx<Offset, Size>`, `object_at_argument<Index, Size>`, `bytes_at_argument<Index, Offset, Size>`, M12-D6) cover the common shapes; put one whose template arguments hold a comma in parentheses (`(footprints::bytes_at_ecx<0, 4>)`), since it is a macro argument. A method of a global object still declares `object_at_ecx`. A function that writes through a linked list or other scattered nodes names each node's written bytes with `each_or_span` (nodes in one heap) or `each_or_clusters` (nodes that may lie in different heaps: past the regions left it cuts the addresses at their widest gaps, so a region never spans decommitted arena pages that A/B would read); see `radix_pass_sorted` in `footprints_support.cpp`. Bound the walk and let a list too long or looping overflow the footprint, which stops an A/B run. `jsrf-native` ignores footprints.
   - The lockstep-only reason (or `nullptr`) is given when A/B cannot compare the row (M11-D3): the function reserves, commits or frees memory in the kernel (directly, or through the heap, `VirtualAlloc` or any lockstep-only row), which A/B's snapshot cannot roll back. `--ab` refuses such a row and the hash compare checks it.
   - Update the counts in the table tests.
7. **Check it in the game**, in deterministic mode from a warm snapshot.
   - `--ab <names> --ab-every 1` must run to `--run-for` without exit code 5, with comparisons of each function in the `A/B: ...` line. A function no script reaches is listed with its unit tests (`game/src/matrix/README.md`).
   - A run with every real replacement must match a pristine run's hash log (`integration_diff`), both with `--stack-scrub` (M11-D8). If a set diverges, `tools/bisect_replacements.py` names the culprit.
   - `jsrf-native` with every override must match the hybrid host's `--recompiled all` run with every replacement (`integration_native`, M14-D10): a decompiled function's call leaves the guest stack as the hybrid host's register-keeping entry does (`native::run_game_row`). Each row's slot runs its compile-time bridge (`native::run_typed_game_row<F, C>`, which `native::make_game_override<F, C>` pairs with the row's adapter and call shape from the one function and convention in `game_overrides.cpp`'s `JSRF_ROW`, spec M18-D7), which leaves exactly what `run_game_row` leaves and runs `run_game_row` itself when a write observer is installed; `tests/native/test_typed_game_row.cpp` compares the two for every parameter and result kind.
   - Run `bash scripts/portable_check.sh` in WSL.
   - `python tools/decomp_progress.py` reports the progress.

Rules that are easy to break:
- Never enable a planted replacement (`JSRF_REPLACE_PLANTED`) by default; it exists to prove the checks catch a wrong one.
- A replacement runs on the host stack in deterministic mode (M4b-D13). Only the hybrid layer (`game::orig`, the A/B entries) calls the original, through `xkrnl::call_guest_regs`.
- A/B compares the result, the game globals and the row's footprint. A write anywhere else is applied twice and never compared. So a row that writes heap memory needs a footprint even when it takes no pointer. `--ab` refuses a pointer parameter or a method without one.
- A/B puts the original's bytes back for one call, which is safe only while the run token stays with the caller. So `--ab` needs `--deterministic`, and an original that waits or moves the virtual clock stops the run (M7-D4).
- Decompiled code writes nothing to the guest stack, but the original wrote its frames there, and the game reads stack it never wrote. So hash logs are compared only between runs that both use `--stack-scrub` (M11-D8), which zeroes the 4 KB of guest stack below every row's call. Never compare a scrubbed run with an unscrubbed one.
- The heap, the CRT's `malloc` family and XAPI's virtual memory are decompiled bit for bit (M11-D1): the heap's bytes are hashed every frame, stale bytes included. They take and return guest addresses, unlike other game code.
- `functions.csv`'s origin decides what counts as game code. A function Ghidra calls game code that is really library code gets a row in `symbols/library_overrides.csv` (M11-D5), which `ExportSymbols.java` applies and `validate_symbols.py` checks; `decomp_progress` counts library functions on their own line.

## Recompiling game code

The static recompiler of spec M13 (`docs/superpowers/specs/2026-10-07-m13-vita-port-design.md`).

- **Generated code is never committed** (rule 3). `tools/recomp/recomp.py` writes the translation of the user's XBE into `<build>/recomp/` when the build has `-Xbe`, and CMake builds it as `game_recomp`; `JSRF_RECOMP_DIR` builds a translation written before (WSL, the Vita). Only the translation of `tests/recomp/fixtures.py`, hand-assembled test programs, is committed (`tests/recomp/generated/`); regenerate it whenever the translator's output changes (the `recomp` ctest fails until you do).
- **Change the translator test first**: a fixture in `tests/recomp/fixtures.py` (its bytes and the disassembly they must decode to), its expected behaviour in `tests/game/test_recomp_fixtures.cpp`, and the translator's decision in `tools/recomp/test_recomp.py`.
- **Check on the game.** `--recompiled all` (deterministic mode only) runs every game function's translation; compare a scrubbed run's hash log with a pristine one's, and run `--ab recompiled` (`--ab-every 1` for every call). A difference names the function, the call and the first differing register or byte; a stack byte is placed by the call's ESP in the message.
- **The translation is exact or it is wrong.** It must leave every register, flag a later instruction reads, stack byte and x87 value the original leaves, the CRT's `_ftol` included (`crt_ftol`). Known, documented deviations only (spec M13-D5, D6, D12): an x87 value that does not come from FADD/FSUB/FMUL/FDIV/FSQRT is rounded to a double at once where the x87 keeps 64 bits until the next arithmetic; FNSTSW's sticky flags track PE, DE and UE but not IE, ZE or OE, and FST/FSTP m64 sets UE for every denormal double where the x87 sets it only when the store rounds; MXCSR does not collect the translation's own SSE flags, and STMXCSR reports PE set, as FNSTSW does; the rounding control is honoured by FIST/FISTP/FRNDINT only; RDTSC reads the virtual clock; the transcendentals are std:: off the hybrid host.
- **No exception records near guest code.** On the hybrid host `fs:[0]` (the game's SEH list) is the Windows TEB's ExceptionList, which MSVC also uses for every function that holds an object with a destructor. Translated code, `recomp_rows.cpp`'s hooks and the A/B runner's `log_write`/`run_row` hold no such object (`atomic_begin`/`atomic_end`, not a guard; containers only in noinline helpers). Check a change there with `dumpbin -disasm` for `fs:[00000000h]` in the debug build, where debug iterators add records.
- **The hosts leave the same bytes** (spec M14-D10): a host call on `jsrf-native` leaves on the guest stack what the hybrid host's stack switch and register-keeping entry leave (`native::run_adapter`, `native::run_game_row` and its compile-time twin `native::run_typed_game_row`; their files compile with the vectorizers off, `JSRF_BRIDGE_OPTIONS` in `host_native/CMakeLists.txt`), a host->guest call leaves `xkrnl::kGuestCallReturnAddress`, and host code never changes the guest's MXCSR. A change to either host's entries changes both, and `integration_native` checks them.
- **An override pops what the original's RET n pops**: `jsrf-native` checks every XDK and decompiled-function override against the translation's `DispatchEntry::ret_bytes` at boot.
- **Native hot paths install like the four of spec M16-D16** (`host_native/runtime/*_install.cpp`, called from `host_native/boot.cpp` after the decompiled rows): resolve the entry through `game::recomp::dispatch_entries()`, never through generated symbol names; require the original's RET n there; install a whole native `Cpu` function with `native::override_with_function` (it tracks the slot for `clear_overrides`); a helper that is a translation (the collision gather's six, the model walker's 0x5D3B0, the material record's 0x476C0) is resolved the same way and called through its slot, read at each call; a helper that is a decompiled game row may instead be bound at compile time with `run_typed_game_row` / `run_unobserved_typed_game_row`, after a startup `game_row_matches` check (the walker's other seven, the material record's, the attachment's nineteen), because that check, not the slot, proves the row is the selected one; skip (installed = false) when a helper's game row is not the selected one or another override owns the slot, so `--replacements none` keeps every translation; check the original's entry bytes from Ghidra and log one line. Unless the body tracks every write itself, require a null write hook.
- **Translated memory access** (spec M16-D9): every translated function reaches guest memory through its `const Memory mem;` and takes `Cpu& JSRF_RC_RESTRICT c`. A native build uses `DirectMemory` (the base in a register, no write hook); a build that installs `g_write_hook` sets `JSRF_RECOMP_TRACK_WRITES`, and the hybrid host always tracks. Every backward jump emits `JSRF_RC_LOOP_BARRIER()`: without it a call-free spin on a guest flag compiles to `b .` (CRI's idle thread 0x0013B180; fixture `spin_on_flag`). Keep the barrier and the `restrict` contract (no runtime helper the translation calls without `c` may touch a `Cpu`) when changing the emitter.
- **Indirect calls read the target's slot when they run** (spec M18-D7, Task T5.3; `game/recomp/runtime.h`): the indirect-call table that `set_dispatch` builds holds each entry's address and a pointer to its slot, never a `Function`, so an override installed at any time is what runs and nothing has to be invalidated. Do not cache a `Function` read from a slot across calls that may change it. Each translated site checks its target's home bucket inline and makes its own call (`call_indirect_at_site`; a miss, or a target with no entry, goes through `call_indirect`); a native hot path that calls through a guest pointer uses either. `JSRF_RC_CALL_INDIRECT` reads the operand before it pushes the return address, as CALL does (fixture `call_below_stack`).
- **Raise `TRANSLATION_FORMAT` with any change to what the translator writes** (`tools/recomp/recomp.py`, spec M16-D13). It is stamped into `recomp_generated.h` as `JSRF_RECOMP_FORMAT`, and a `JSRF_RECOMP_DIR` build refuses a missing or other format (`tools/recomp/format.cmake`, ctest `recomp_format_guard`): "the translation predates the current recompiler; re-run tools/recomp". Regenerate `tests/recomp/generated/` in the same change.
- **fs: has two bases**: `fs:[0]` is the thread's TIB (`Cpu::tib_base`), every other offset its KPCR (`Cpu::fs_base`), as `symbols/fs_accesses.csv` classes them.
- **The translator also finds code Ghidra never disassembled** (`tools/recomp/gaps.py`, spec M14-D12): functions reached only through a pointer in data, an immediate, a found function's call or a tail jump. They are `sub_XXXXXXXX` in the translation and `found` lines in `recomp_manifest.txt`, with the reference that found each. A native run that reaches code with no translation stops with `TRAP native: no translation and no host function at <address>`; find why the rules missed it before adding one.
- **Only call-only starts are patched.** An entry that code jumps or falls into, or one inside a function, has no return address at ESP when x86 code reaches it, so the host never patches it; it runs from translations only (`kEntryCallOnly`, spec M13-D11). Nor is a start that lies inside another translated function's instruction (Ghidra's FUN_00100000 inside 0x000FFFD0's MOVZX): the translator demotes it, and the hybrid host checks each row against the others' `DispatchEntry::code_bytes`.
- **Every target the game reaches through data must resolve** (`tools/recomp/tables.py`, `coverage.py`; `docs/superpowers/notes/2026-10-18-recomp-table-coverage.md`): table jumps' cases, vtable rows, call tables' rows (`call [index*4 + table]`, or a row loaded and called), the values stored into a function pointer the code calls through, and the routines handed to `CreateThread`, `_atexit` and the kernel's DPC, APC and interrupt functions. A table jump's rows come from the checks on every path to it (JA/JBE n + 1, JAE/JB n, byte tables, masks, memmove's NEG and SUB borrow), or, with none, from the export's marks, zero rows and known starts; each translation reads the live row and sends a row it was not translated with through the dispatch table. The generation fails when one has no translation (`missing` lines in the manifest); fix the rule that missed it, never the manifest. What the guard cannot require (a register's value, exception handlers, data that only looks like an address) is listed in the note.

- **Prepare ARM floating-point state per guest thread.** Vita defaults flush denormals and use default NaNs; native installation and each guest thread's first CPU initialization clear FPSCR DN/FZ/RMode (M15-D13). Translated SSE arithmetic preserves SSE NaN priority, and newly invalid x87 arithmetic on numeric operands returns negative indefinite. Keep the PC's hardware arithmetic for ordinary results, but resolve a NaN result by the SSE rule there too (a compiler may swap commutative operands, which changes the NaN; M15-D13 as amended 2026-10-18); the device evidence and limited x87 NaN scope are in `docs/superpowers/notes/2026-10-10-m15-floating-point.md`.

## Verified binary facts (spec §4)

| Fact | Value |
|---|---|
| Base | `0x00010000` |
| Entry | `0x00148023` (XAPI startup) |
| Kernel thunk table | `0x001C3F60`, 120 imports |
| TLS | directory `0x001E0C2C`, index `-5` |
| Certificate | title `0x5345000A`, version 1, region 1 |
| XAPI thread startup | `0x00147EBB` (`xapi__FUN_00147EBB`), SystemRoutine of every CreateThread |
| TLS area | `align16(raw + zero fill) + 4` bytes = `0x14`; StackBase = TlsData + size |
| D3D default state | `0x001919C0` (called by CreateDevice's init `0x00192090`): identity transforms from `0x0019A170`, render states 57–145 from the dword table `0x0019A5C0` (skipping 116 and 135), texture-stage states from the byte table `0x0019A5A0`; facts note §5 |
| NV2A viewport constants | `c[-38]` / `c[-37]` are the viewport scale/offset registers (`XFCTX_VPSCL` 0x3A, `XFCTX_VPOFF` 0x3B), written by `0x0018F3B0`; for 640×480 with D24S8 (320, −240, 16777215, 0) and (320.53125, 240.53125, 0, 0); facts note §2 |
| Screen-space offset | `SetScreenSpaceOffset(0, 0)` stores 0.53125 (`0x0019A040`); facts note §2 |
| XBE header | at `0x00010000` on a hybrid page: the XBE header plus `"MZ"`/`e_lfanew` and a copy of the NT headers, so SEH and minidumps keep working (spec M2-D3, §3.2) |
| XPP device types | `XDEVICE_TYPE_GAMEPAD` 0x001BC860, `XDEVICE_TYPE_MEMORY_UNIT` 0x001BC7E0; the replacements compare the pointer (survey `2026-10-05-m4-survey.md` §1.1) |
| XInput layouts | `XINPUT_STATE` 22 bytes, `XINPUT_CAPABILITIES` 25 bytes (wButtons at +3), `XINPUT_FEEDBACK` Rumble at +0x42; `libs/xapi/include/xapi/xinput_types.h` |
| D3D globals | `0x0019DCE0`-`0x0019E340`: the D3D shadow state (render-state shadows, slot and dirty bits), written only through `xd3d8::detail::shadows()` (`docs/superpowers/notes/2026-10-02-m3a-surface.md` §2.2) |
| Vblank | counter `0x00265174`, callback `0x0015F9D0` (the game's default vblank callback, run at 59.94 Hz by the `xd3d8` vblank source; spec M3a §3.4 and §4.6, surface notes `docs/superpowers/notes/2026-10-02-m3a-surface.md` §4) |
| `QueryPerformanceCounter` | `0x00145560`: stdcall, original is RDTSC; replaced by `xapi` with a 733,333,333 Hz counter (`xplat_monotonic_ns`); spec M3a §4.6, surface notes §4 item 8 |
| `NtUserIoApcDispatcher` | kernel export, ordinal 232 |

## Commits

- One logical change per commit. Never amend or rebase shared history.
- End each message with a `Co-Authored-By:` line naming the model that actually wrote the change.
- The `Co-Authored-By:` line names the actual model, whichever tool ran it, with that vendor's no-reply address; for example `Claude Opus 5.5 <noreply@anthropic.com>`.
- Never `git add -A`. Inside `.claude/` and `.codex/` only the `agents/` folders are committed; `.superpowers/` is local scratch. `.gitignore` enforces both.
