# M15 Vita Platform Implementation Plan

> **For agentic workers:** the main session runs this plan inline (AGENTS "How work is organised"). Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** `jsrf-native` runs on the PS Vita: a VPK built in WSL from the user's own translation boots the user's game files from `ux0:data/jsrf/`, draws through GLES2 on vitaGL, plays sound, reads the Vita's buttons, reaches the title and the garage, and writes the PC's hash log.

**Architecture:** The Vita runs the same `jsrf-native` as the PC. Only three things differ there: the platform files (`host_common/vita/platform.cpp`, xplat's `src/vita/`), the entry (options from `jsrf.cfg`, defaults under `ux0:data/jsrf/`), and the budget (newlib's heap reserved before `main`, then the guest block at boot before vitaGL's pools).

**Tech stack:** VitaSDK (GCC 15.2, newlib, vitaGL, SDL3-static), CMake 3.28 + Ninja in WSL, the translation from a Windows build (`JSRF_RECOMP_DIR`).

**Spec:** `docs/superpowers/specs/2026-10-07-m15-vita-platform-design.md`. Also: M13 §3, M14 (D1, D8, D10), and the GLES2 note `docs/superpowers/notes/2026-10-07-gles2-vita-notes.md`.

## Global constraints

- AGENTS' rules hold:
  - test first;
  - warning-free on every preset, in the portable check, the Linux builds and the Vita build;
  - README current.
- Never commit game data or the XBE's translation. The VPK holds the translation, so it stays under `build/` and is never distributed (rule 3).
- The PC's behaviour does not change. `integration_native` and `integration_recomp` pass before the PR.
- Nothing on the device is claimed until a device run shows it (spec M15-D10). The user explicitly directed testing on their devkit through TMServer; Vita3K installation still needs separate permission.
- Downloads (Vita3K, packages) need the user's explicit permission.

---

### Task 1: The spec and the option file (M15-D2)

- [x] Prepare isolated `codex/m15` from M14b and merge main after PR #19, before integration. Commit the spec, with D5 amended: M14b added `Config::host_thread_stack_bytes`, and the Vita sets it from Task 5's measurement.
- [x] Test first, `tests/host_common/test_option_file.cpp`:
  - `host::read_option_file(path, args, err)` reads one option per line into `args`, its value split from it at the first space, the rest kept whole (a path may hold spaces);
  - blank lines and lines starting with `#` are skipped;
  - a missing file is no error (no options);
  - an unreadable file is an error;
  - `parse_cli` of the file's options followed by argv lets argv win for single-valued options (`--run-for`).
- [x] `host_common/cli.cpp`: `--options <file>` on both hosts. The Vita entry reads `ux0:data/jsrf/jsrf.cfg` without it.
- [x] README's options table gains `--options`. Commit.

### Task 2: The libraries and `host_common` on the Vita (M15-D1, D3)

- [x] `cmake/vita_build.cmake` adds `xapi`, `xd3d8`, `xdsound` and `host_common`. Fix what VitaSDK's GCC and newlib refuse (expect: 64-bit `printf` formats, `std::filesystem` corners, thread priorities).
- [x] `host_common/vita/platform.cpp`:
  - `executable_path` is `app0:/eboot.bin`;
  - `current_thread_id` is `sceKernelGetThreadId`;
  - `open_file` and `open_log_file` are `fopen`;
  - descriptor writes use newlib's `write` on fd 2 and the log's `fileno`; newlib translates these to kernel handles (Vita notes §4), and the logger mirrors crash messages to both.
- [x] `host_common/CMakeLists.txt` chooses `vita/` when `VITA` is set.
- [x] Commit.

### Task 3: `jsrf-native` for the Vita, packed (M15-D1, D2)

- [x] `host_native/CMakeLists.txt` builds `jsrf-native` on the Vita when `game_recomp` exists. `vita_create_self(UNSAFE)` (vitaGL), `vita_create_vpk(jsrf.vpk JSRF00002 ...)`, with `symbols/` packed as `app0:symbols/` (committed facts) and placeholder LiveArea art from `apps/vita_smoke/livearea/make_placeholder_art.py`, given a label argument.
- [x] `host_native/main.cpp`: on the Vita, argv is empty, so the entry builds the defaults from M15-D2 (`--xbe ux0:data/jsrf/game/default.xbe --userdata ux0:data/jsrf/userdata --log ux0:data/jsrf/jsrf.log --renderer gles2`), then `ux0:data/jsrf/jsrf.cfg`, through Task 1's reader. A test checks the defaults on the PC with `--options`.
- [x] `scripts/vita_build.sh` takes `JSRF_RECOMP_DIR` from the environment into the cache, and copies `jsrf.vpk` next to `jsrf_smoke.vpk` when it is built.
- [x] The VPK builds warning-free. Commit.

### Task 4: The memory plan (M15-D4)

- [x] Measure on the PC: a `jsrf-native` run of `new_game.txt` logs the arena's peak, as reserved and as committed bytes, with the highest address in use, at exit (`xkrnl`: one log line, tested on a fake arena).
- [x] The native boot reserves the guest block (161 MiB on the Vita) before the renderer. Installed newlib reserves its heap before main through `_newlib_heap_size_user` (64 MiB from the PC measurement; no `sceLibcHeapSize` reference in this runtime). Rhi leaves 8 MiB still-free user RAM outside vitaGL, from Task 5's stack budgets plus headroom; values and limitations are in the memory note. Free-memory logs prepare device verification in Task 9.
- [x] If the block cannot be had, the start is refused with its size in the log (exit code 1). A test with a failing reservation hook covers it.
- [x] Commit.

### Task 5: Thread stacks and workers (M15-D5)

- [x] Measure on the PC: committed backing of every guest thread in `new_game.txt`'s 60 s on x64 (Windows `VirtualQuery` at exit or run completion for live threads), logged per thread. This is an upper bound, not an exact call depth.
- [x] Set the Vita's `host_thread_stack_bytes` from it with a margin, and the main thread's stack (`sceUserMainThreadStackSize`) likewise, citing the numbers.
- [x] `VertexWorkers` on the Vita: the application cores (3) minus the game thread.
- [x] Native CPU `thread_local` isolation is checked with two concurrent host threads at every native boot, before guest allocations. A unit test also checks the calling CPU/KPCR remain unchanged. Executing the check on the device waits for Task 9.
- [x] Commit.

### Task 6: Input and the exit (M15-D7, D9)

- [x] Test first, `tests/xplat/test_vita_pad.cpp` (pure, every host): the map from the Vita's buttons, sticks and touch points to an Xbox pad snapshot:
  - L/R as the triggers, fully pressed;
  - the rear panel's halves as White and Black;
  - the front panel's lower corners as the stick clicks.
- [x] `libs/xplat/src/vita/pad.cpp` reads `sceCtrlPeekBufferPositive` and `sceTouchPeek` into the map, if SDL's Vita gamepad does not give all of it.
- [x] `end_process` on the Vita calls `sceKernelExitProcess`. Holding Start and Select for 2 s ends the run (`user quit`, exit code 0), detected in the host's pump. A crash handler is added if the SDK has one; otherwise the log's last line names where it stopped.
- [x] Commit.

### Task 7: The renderer on the Vita (M15-D6)

- [x] Shader cache: installed archive API/framing verified; bounded records keyed by exact sources, attribute bindings and driver archive, with SDK validation and compile fallback. Desktop tests and Vita build pass; actual round trip is Task 9.
- [x] Pacing: retain the kernel's 59.94 Hz source and disable vitaGL's extra display wait. Verified archive behavior, actual-context regression and completed production opening route are recorded in the Vita/performance notes.
- [x] Commit the cache implementation and the device-verified pacing decision.

### Task 8: The transcendentals off the hybrid host (M15-D11)

- [x] Count `game::x87`'s portable sequences and the translation's portable x87 instruction bodies separately, at successful native exit. No-overrides and default-overrides routes both match their M14b references (census note `2026-10-09-m15-x87.md`).
- [x] If any are reached, Task 9's cross-host compare decides whether newlib and the PC's C library differ there. The corrected no-override and default-override device routes each match all 3,597 PC frames after ARM state, SSE estimate/invalid-result and numeric x87 invalid-result fixes (floating-point and device notes).
- [x] Commit the census (d98442c); any device divergence fix is a later Task 9 commit.

### Task 9: The device (M15-D10), through TMServer

- [x] Stage the user's game files and private package through TMServer on their devkit. Corrected GLES2 renders the title and garage in Console Size mode. The production bounded-recording run renders all 3,597 frames and exits normally; prototype live input passes menu/dialogue and user quit.
- [x] The cross-host compare: corrected deterministic device routes match all 3,597 PC reference frames, including the protected GLES2 default route and null no-override route. The latest queue/pacing/error-propagation package separately matches all 3,597 reference lines with the null renderer (device note).
- [x] The speed: observer-free production title/menu and garage-dialogue frame lines plus the qualified suspended-PC profile identify M16 starting candidates (`2026-10-10-m15-performance.md`).

### Task 10: M15 integration, review, PR

- [x] Full x86 debug suite with the real XBE: 18/18, 3,300.86 seconds. Final x64 suite: 7/7, 89.05 seconds. Linux GCC/Clang: 1,241 cases each. Portable GCC/Clang/FMA/ARMv7 and the final Vita package pass; AArch64 is unavailable and skipped. Composed SDK wrapper checks pass 8/8 on MSVC and GCC; actual-context pacing regression passes.
- [x] README (the Vita section: building, installing, the files to copy, what a device showed), AGENTS, and the spec.
- [x] Whole-branch review by `sdd-reviewer` on the strongest model; one fix round closes all material source findings. Final validation and limits are recorded in the device note.
- [x] PR #20 merged with a merge commit (`5b095f25fb6923daa4f616d42cdd63e8d1fbb5ab`).
