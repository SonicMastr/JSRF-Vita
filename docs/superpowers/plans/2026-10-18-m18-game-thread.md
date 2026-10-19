# M18 Game Thread to 60 fps Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans (the main session executes inline, AGENTS "How work is organised") or superpowers:subagent-driven-development for a task handed to a worktree batch. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The game thread to 60 fps shown in gameplay and full game speed with catch-up in gameplay, the garage, free roam and the stage, on the Cortex-A9, measured first and built lever by lever behind gates.

**Architecture:** T0a commits the instruments (thread census, GPU-limit signals, game phase timers, a recording-discard mode, audio counters with the ADX server's wake latency, a scene signature, the pacing line's tick) and puts the two T1 routes into `integration_native`. T0b measures base on the devkit and evaluates the stop rules G1-G5. Each later mechanism (D4a, D4, D5, D6, D7, D8) is built only past its gate, and kept only by pass rule 3.

**Tech Stack:** C++17 (libraries), C++20 (hosts), SDL3, VitaSDK (`sceKernelGetSystemInfo`, `sceKernelGetThreadInfo`, libgxm), doctest, Python 3 for the T0b analysis, PowerShell 5 for the device harness.

**Spec:** `docs/superpowers/specs/2026-10-18-m18-game-thread-design.md`. Read it with this plan; decision numbers (M18-Dn) refer to it. Its review map is `docs/superpowers/notes/2026-10-18-m18-design-review.md`, its facts `docs/superpowers/notes/2026-10-18-m18-game-thread-facts.md` ([facts §n]).

## Global Constraints

- **Deterministic runs stay byte-identical.** Every instrument is either host-only (it reads counters and guest words, writes no guest memory, takes no run-token preemption point) or refused with `--deterministic` (exit code 2). `--game-phase-timers` and `--d3d-discard` are refused there (M18-D9); the census, the scene signature, the audio counters and the pacing line's tick are allowed and proven byte-identical by `integration_native` (Task T0a.8).
- **No exception records near guest code.** Code the draw-tick hook (`0x0015FA20`) or an xd3d8 entry reaches on the game thread touches only trivially destructible state (AGENTS "Recompiling game code"; `host_common/pacing/draw_tick.cpp`). The phase timers publish a plain struct through a sequence counter; the render thread formats the line.
- **Stay out of D5a's storage.** Zero-copy arenas (M17-D5a) are built on `claude/wt-zero-copy`. T0a touches `FrameQueue` and the render loop only to count waits: `FrameQueue::wait_stats()`, `note_parked()`, `queued_for_ns()` and `RenderLoopCounters`. When D5a merges, its parking calls `queue.note_parked()` where it parks a recording and adds its fence waits with nothing queued to `RenderLoopCounters::fence_idle_ns` (both one line; Task T0a.1 says where).
- **Game data stays out of the repository** (AGENTS rule 3). Logs, frame lists, profiles and the T0b harness's run folders live outside it.
- **CLI and README.** Options, defaults and exit codes are exactly M18-D10's table. README's options table, exit codes and "What a run shows" change in the same commit as each option or line (AGENTS rule 6). A flag the Vita reads from `ux0:data/jsrf/jsrf.cfg` is listed in `flag_option` (`host_common/cli.cpp`), so the file's line takes no value.
- **Process.** Test first, doctest. Build with `scripts/build.ps1`, one PowerShell process per preset, warning-free. Commit per instrument with `Co-Authored-By:` naming the model. Never `git add -A`.
- **Device runs** follow `notes/2026-10-17-vita-devkit-measurement.md` and M18-D0's method: reboot first, interleaved pairs, Console Size, scene signature checked.

## Review Focus

- **A wait attributed to the wrong holder.** `FrameQueue::wait_stats()` splits the game's acquire waits by who held the oldest outstanding recording while the game waited. A wait that starts while the render thread executes and ends after D5a has parked that recording must be split between "executing" and "gpu fence". Test "an acquire wait is split by the holder over time" in `tests/rhi/test_frame_queue.cpp`.
- **A window that never closes, or closes on a tick the frame lines skip.** The census and the scene signature open a window at the first presented frame whose frame (or tick) reaches its first, and close it at the first that reaches its last. Catch-up 3 presents one frame in up to three ticks. Tests "tick windows open and close on the first frame at or past their bounds" and "a window the run never reaches says so".
- **An instrument that changes the game.** The hash compare of `integration_native` runs jsrf-native with `--scene-windows` against the hybrid host's run without it (Task T0a.8).
- **The display queue's backlog read as GPU time.** The submit-to-fragment time is taken at the display-queue callback, which libgxm calls after the frame's fragment work and after the previous entry's flip. A frame whose callback found the display thread still busy with the previous entry is counted as display-bound, not as a GPU sample. Test "a callback right after the previous flip is display-bound" in `tests/rhi/test_gxm_gpu_limit.cpp`.

---

## Phase 0: instruments (T0a, PC) and base measurement (T0b, device)

### Task T0a.1: thread census

**Files:**
- Create: `libs/xplat/src/common/thread_registry.cpp` (the registry, every target), `libs/xplat/src/vita/census.cpp` (`sceKernelGetThreadInfo`, `sceKernelGetSystemInfo`), `libs/xplat/src/common/census_none.cpp` (desktops: no statistics), `host_common/measure_windows.{h,cpp}`, `host_common/thread_census.{h,cpp}`, `host_common/pacing/game_tick.{h,cpp}`
- Modify: `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/sdl/thread.cpp` (register each thread it creates), `libs/xplat/CMakeLists.txt` (`SceLibKernel_stub` on the Vita), `libs/rhi/include/rhi/rhi.h` and `libs/rhi/src/frame_queue.cpp` (`wait_stats`, `note_parked`), `host_common/render_loop.{h,cpp}` (`RenderLoopCounters`), `host_common/cli.{h,cpp}`, `host_common/CMakeLists.txt`, `host_native/boot.cpp`, `README.md`
- Test: `tests/xplat/test_thread_registry.cpp`, `tests/rhi/test_frame_queue.cpp`, `tests/host_common/test_measure_windows.cpp`, `tests/host_common/test_thread_census.cpp`, `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- Produces (xplat, C):
  - `void xplat_thread_register_current(const char* name)`; `size_t xplat_thread_registry(xplat_thread_record* out, size_t max)` with `xplat_thread_record { uint64_t id; char name[32]; }`, id = `xplat_thread_current_id()` of the thread (the SceUID on the Vita). `xplat_thread_create` registers every thread it starts.
  - `int xplat_thread_stats_of(uint64_t id, xplat_thread_stats* out)`: `{ run_us, last_cpu, cpu_changes, priority, affinity }` from `sceKernelGetThreadInfo` (`runClocks`, `lastExecutedCpuId`, `changeCpuCount`, `currentPriority`, `currentCpuAffinityMask`); 0 on a desktop.
  - `int xplat_read_cpu_stats(xplat_cpu_stats* out, int max)`: `{ idle_us, switches }` per CPU from `sceKernelGetSystemInfo` (`cpuInfo[i].idleClock`, `threadSwitchCount`); returns how many CPUs it filled, 0 on a desktop.
- Produces (rhi): `FrameQueue::WaitStats { acquire_waits, acquire_ns[Holder], pop_waits, pop_wait_ns }`, `enum class FrameQueue::Holder { GpuFence, Queued, Executing, Other }`, `WaitStats wait_stats() const`, `void note_parked()`.
- Produces (host_common): `struct MeasureWindow { bool by_tick; uint64_t first, last; std::string label() const; }`, `bool parse_measure_windows(const std::string&, std::vector<MeasureWindow>&)` (`a-b` frames, `ta-b` ticks, at most 64), `class WindowTracker` (opens a window at the first frame whose frame or tick reaches `first`, closes it at the first that reaches `last`), `struct CensusSample`, `class CensusWindows` and `CensusSample take_census_sample(const rhi::FrameQueue&, const RenderLoopCounters&, uint64_t frame, uint32_t tick, uint64_t now_ns)`; `std::optional<uint32_t> read_game_tick()` (`*(0x0022FCE0)` + `0x87E0`).
- Produces (CLI): `--thread-census <windows>`, Vita only: on a PC build exit code 2, `--thread-census is PS Vita only`.

- [ ] **Step 1:** Write the failing tests:
  - `xplat_thread_create` registers its thread under its name and id; `xplat_thread_register_current` adds the caller; a desktop's `xplat_thread_stats_of` and `xplat_read_cpu_stats` return 0.
  - `FrameQueue::wait_stats`: a producer that waits for recycled storage while the consumer executes counts its wait as `Executing`; after `note_parked()` the rest of the wait counts as `GpuFence`; a frame still queued counts as `Queued`; `pop_wait` that waits counts a pop wait; the sum of the holders equals the wait's time within the test's clock tolerance.
  - `parse_measure_windows`: frames, ticks, mixed lists, the 64 limit, `t` without digits, `0-5`, `9-3` refused.
  - `WindowTracker`: frame windows open at their first frame and close at their last; tick windows open and close on the first frame at or past their bounds when catch-up skips ticks; overlapping windows each get their events.
  - `CensusWindows` over synthetic samples: per-frame thread run, CPU idle and switches, "other work" (busy CPU time beyond our threads), the waits line with the holder split, a window never reached reports `not reached`, a thread that exited during the window is reported with what it ran.
  - CLI: `--thread-census 121-1111,t3600-4400` parses on the Vita path (`parse_cli_with_gxm(..., true)`), is refused on the PC path with exit 2's message, and reads from `jsrf.cfg` as a valued option.

  Run `jsrf_tests.exe -tc="*census*,*registry*,*measure*,*FrameQueue*"`; expect compile failures.
- [ ] **Step 2:** Implement. The registry is a fixed table of 64 records under a mutex, with an overflow count. `pop_wait` times only its condition wait. The holder over a wait is re-evaluated at every queue event under the queue's lock (push, pop, recycle, `note_parked`): a recording the consumer popped and has not recycled is `Executing` until `note_parked()` moves it to the parked count; any parked recording makes the holder `GpuFence`; else a queued frame makes it `Queued`; else `Other`.
- [ ] **Step 3:** Wire the census into `jsrf-native` on the Vita: register the main thread as `main (render)`, name each guest thread `xbox thread 0x<start routine>` (the game thread is `0x00147FB4`, CRI's ADX server `0x0013B2A0`), sample in `frame_presented` at window events only, log a window's lines when it closes, and `not reached` lines at exit. Lines:
  - `thread census <w>: <frames> frames, <ticks> ticks, <ms> ms a frame`
  - `thread census <w> <name> (0x<id>): <ms> ms a frame on cpu <c>, <n> cpu changes, priority <p>, cpus 0x<mask>`
  - `thread census <w> cpu<i>: idle <ms> ms a frame, <n> switches`
  - `thread census <w> other work: <ms> ms a frame` (CPU time busy beyond the registered threads: libgxm's display queue, system threads)
  - `thread census <w> waits: game acquire <ms> (gpu fence <a>, queued <b>, executing <c>, other <d>), render pop <ms>, render fence idle <ms> ms a frame`
- [ ] **Step 4:** README: the option row, exit code 2's refusal, the census lines. Both presets' `jsrf_tests.exe`; expect PASS.
- [ ] **Step 5:** Commit.

**D5a merge note.** Where D5a's render loop parks a recording (`parked.push_back(...)`), add `queue.note_parked()`; where it waits for the newest parked fence with nothing to execute, add the wait to `hooks.counters->fence_idle_ns` and `fence_idle_waits`. `wait_stats` then splits the game's waits as M18-D1 asks.

### Task T0a.2: GPU-limit signals for G1

**Files:**
- Create: `libs/rhi/src/gxm/m17/gpu_limit.{h,cpp}` (portable), `libs/rhi/src/gxm/m17/vita/gpu_waits_vita.{h,cpp}`
- Modify: `libs/rhi/include/rhi/rhi.h` (`GpuOptions::frame_queued_for_ns`, `FrameQueue::queued_for_ns`), `libs/rhi/src/frame_queue.cpp`, `libs/rhi/src/gxm/m17/vita/display_vita.{h,cpp}` (the callback's stamp), `libs/rhi/src/gxm/m17/vita/draw_vita.cpp` and `texture_arena_vita.cpp` (timed waits), `libs/rhi/src/gxm/m17/vita/renderer_vita.cpp`, `libs/rhi/CMakeLists.txt`, `tests/cmake/vita_gxm/m17_core.cmake`, `host_native/boot.cpp`, `README.md`
- Test: `tests/rhi/test_gxm_gpu_limit.cpp`, `tests/rhi/test_frame_queue.cpp`

**Interfaces:**
- Produces: `uint64_t FrameQueue::queued_for_ns() const` (how long a frame has waited unexecuted; 0 when none); `GpuOptions::frame_queued_for_ns` (`std::function<uint64_t()>`, the host passes the queue's); `rhi::gxm::m17::GpuLimitWindows` over `--gxm-scope-windows`' windows with `add_wait(frame, wait_ns, queued_for_at_end_ns)`, `add_fragment(FragmentSample)`, `add_frame(frame)` and `lines()`; `FragmentSample fragment_sample(frame, submit_ns, callback_ns, previous_callback_end_ns)`.
- Line, at exit, one per window: `GXM gpu window <a>-<b>: gpu waits <x> ms a frame (<y> with a frame queued); submit to fragment mean <m> ms, max <M> ms, <n> of <k> frames over 15.5 ms, <d> display-bound`.

- [ ] **Step 1:** Write the failing tests: the queued part of a wait is the overlap of the wait with the queued time; a fragment sample whose callback came more than 0.25 ms after the previous callback's end is a GPU sample, one at or before that is display-bound and does not enter the mean, max or over-15.5 counts; per-window sums per frame; a window never reached says 0 frames; `FrameQueue::queued_for_ns` is 0 when empty, grows while a frame waits and drops to 0 on the pop that empties the queue, and a dropped frame keeps the queue's start time.
- [ ] **Step 2:** Implement the portable part. Then the Vita part: every notification wait the render thread makes inside `execute()` (the frame slots' `wait_for_submitted`, `GxmNotifications::wait` for the texture arena and parked targets) goes through `timed_notification_wait`, which adds its time and its queued part to the frame's account. The present stamps the frame's last scene's submission time in its `DisplayEntry`; the callback (libgxm's display thread) writes `{frame, callback time, previous callback end}` into a single-producer ring the render thread drains at each `execute()`. The probe's copy waits are not counted (probes are never in timing runs).
- [ ] **Step 3:** The gxm shim test (`tests/cmake/vita_gxm`) gains the new sources; configure, build and run it on the desktop; expect PASS. Both presets' `jsrf_tests.exe`; expect PASS. README: the line under `--gxm-scope-windows`. PMON stays optional (M17 spike S13).
- [ ] **Step 4:** Commit.

### Task T0a.3: `--game-phase-timers`

**Files:**
- Create: `host_common/pacing/phase_timers.{h,cpp}`
- Modify: `host_common/pacing/draw_tick.{h,cpp}` (a phase observer that makes the hook active), `libs/xd3d8/include/xd3d8/xd3d8.h` and `libs/xd3d8/src/present.cpp` (`Services::swap_began`, `swap_ended`), `host_common/cli.{h,cpp}`, `host/boot.cpp`, `host_native/boot.cpp`, `README.md`
- Test: `tests/host_common/test_phase_timers.cpp`, `tests/host_common/test_draw_tick.cpp`, `tests/xd3d8/test_present.cpp` (or the file that tests Swap), `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- Produces: `class PhaseTimers` with `on_draw_tick(now_ns, const CpuIdle&, tick)`, `on_swap_entry(now_ns, const CpuIdle&)`, `on_swap_exit(now_ns, frame)` (game thread, plain data only) and `std::optional<std::string> take_line()` (render thread); `std::string format_phase_line(const PhaseWindow&)`.
- Line, every 30 presented frames: `phases: update <u>, draw <d>, swap <s> ms a tick; draw-phase idle cpu0 <a>, cpu1 <b>, cpu2 <c> ms; frames <f0>-<f1>, ticks <t0>-<t1>`, with `; unpresented ticks <n> (<ms> ms each)` appended when the window had ticks without a Swap, and `draw-phase idle not on this platform` where `xplat_read_cpu_stats` gives nothing.
- CLI: `--game-phase-timers` (flag; normal mode only: exit code 2, `--game-phase-timers needs normal mode (it installs the draw-tick hook; it cannot be combined with --deterministic)`).

- [ ] **Step 1:** Write the failing tests: a fake clock and idle samples over three presented ticks give the expected update, draw and swap means and the draw-phase idle per CPU; an unpresented tick (hook, hook) is counted as unpresented and not as update; the line appears after 30 Swaps and resets; the "not on this platform" form; `xd3d8`'s Swap calls `swap_began` first and `swap_ended` last (after the vblank wait), once each; the draw-tick hook calls its phase observer with the tick and is active with the observer alone; CLI accepts the flag, refuses it with `--deterministic`, reads it from `jsrf.cfg` as a flag.
- [ ] **Step 2:** Implement. Three clock reads a tick: the draw-tick hook, Swap's entry and Swap's exit; at the hook and at Swap's entry also `xplat_read_cpu_stats`. The game thread publishes each finished 30-frame window through a sequence counter; the render thread's `frame_presented` takes and logs it.
- [ ] **Step 3:** README. Both presets' tests. Commit.

### Task T0a.4: `--d3d-discard`

**Files:**
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h` (`set_discard_recording`), `libs/xd3d8/src/draws.cpp`, `libs/xd3d8/src/texture_cache.cpp` (no early texture creation), `libs/xd3d8/src/present.cpp`, `host_common/cli.{h,cpp}`, both boots, `README.md`
- Test: `tests/xd3d8/test_discard.cpp`, `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- Produces: `void xd3d8::set_discard_recording(bool)`; with it on, every draw entry returns right after its counters (`count()`), `End` records nothing, `CreateTexture` creates no rhi texture; clears, passes, render targets and Present are still recorded, so the render loop still presents and paces.
- CLI: `--d3d-discard` (flag); exit code 2 with `--deterministic`, `--probe-frames` or `--record-frames`.

- [ ] **Step 1:** Write the failing tests: the same call sequence with discard off and on leaves the D3D shadow globals byte-identical and returns the same values; with discard on the pushed frame has no draw, no texture create or update, but its passes, clears and Present; `DrawCounters` count the same draws; the log line `d3d: recording discarded (--d3d-discard)` at set-up. CLI refusals.
- [ ] **Step 2:** Implement; both boots log the line and set it before the guest starts.
- [ ] **Step 3:** README. Tests. Commit.

### Task T0a.5: audio counters and the ADX server's wake latency

**Files:**
- Create: `libs/xkrnl/include/xkrnl/latency.h`, `libs/xkrnl/src/latency.cpp`, `libs/xplat/src/common/underrun_counter.{h,cpp}`, `host_common/audio_stats.{h,cpp}`
- Modify: `libs/xkrnl/src/thread_context.h` (`resume_stamp_ns`), `libs/xkrnl/src/ps_thread.cpp`, `libs/xdsound/src/mix_engine.cpp`, `libs/xdsound/include/xdsound/xdsound.h`, `libs/xdsound/src/outputs.cpp`, `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/sdl/audio.cpp`, both boots, `README.md`
- Test: `tests/xkrnl/test_latency.cpp`, `tests/xkrnl/test_threads.cpp`, `tests/xdsound/test_mix_clock.cpp`, `tests/xplat/test_audio.cpp`, `tests/host_common/test_audio_stats.cpp`

**Interfaces:**
- Produces: `xkrnl::LatencyHistogram` (20 µs bins to 50 ms plus overflow, exact maximum; thread-safe `record(ns)`, `snapshot()`), `LatencySummary summarize(const LatencySnapshot&)` (count, p50, p99, max); `xkrnl::self_resume_latency()` (a thread that suspended itself: from the `NtResumeThread` that brought its count to 0 to its return from `NtSuspendThread`; CRI's ADX server is the only such thread [facts §7]); `xdsound::mix_tick_lateness()` (each mix DPC's start against its 10 ms boundary, `mix_engine.cpp`'s `arm_next_tick`); `xplat_audio_underruns(xplat_audio*)` and `xdsound::audio_underruns()` (SDL's get-callback asks for bytes beyond those queued, `additional_amount > 0`, after the first 2 s of queued output).
- Line, every 600 presented frames and at exit, both hosts, totals since the run started: `audio: late mix ticks <n> (max <ms> ms), underruns <n>, adx wake p50 <a> p99 <b> max <c> ms`, where `<n>` late ticks ran more than 10 ms after their boundary (M18-D5's threshold).

- [ ] **Step 1:** Write the failing tests: percentiles and maximum of synthetic samples (20 µs resolution, the overflow bin, an empty histogram); a guest thread that suspends itself and is resumed records one wake sample, and a thread resumed before it started records none; the mix clock with a fake clock records a tick 5 ms late and one 12 ms late (one late tick, max 12 ms); the underrun counter ignores requests before 2 s of output and counts `additional_amount > 0` after; the audio line's format.
- [ ] **Step 2:** Implement. The stamps are host time and host state only (`ThreadContext`), so deterministic runs are unchanged. The get-callback also registers SDL's audio thread with the census registry (`SDL audio`), without changing its priority (that is T3).
- [ ] **Step 3:** README. Tests. Commit.

### Task T0a.6: the scene signature

**Files:**
- Create: `host_common/scene_signature.{h,cpp}`
- Modify: `libs/xd3d8/src/device.h` (`DrawCounters::run_bytes`), `libs/xd3d8/src/draw_recorder.cpp`, `libs/xd3d8/src/present.cpp` and `xd3d8.h` (`published_draw_totals()`), `libs/xkrnl/src/io_file.cpp` and `kernel.h` (`last_opened_file()`), `host_common/cli.{h,cpp}`, both boots, `README.md`
- Test: `tests/host_common/test_scene_signature.cpp`, `tests/xd3d8/test_draw_totals.cpp`, `tests/xkrnl/test_files.cpp`, `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- Produces: `xd3d8::DrawTotals { uint64_t frames, draws, run_bytes; bool discarded; }` published once per Swap; `run_bytes` counts the guest bytes each recorded draw reads, `(hi - lo + 1) × stride` plus 2 bytes an index, the same on every renderer; `std::string xkrnl::last_opened_file()` (the Xbox path of the last successful `NtCreateFile` or `NtOpenFile` of a file); `class SceneWindows`.
- Line, when each window closes: `scene <w>: draws <x> a frame, runs <y> MiB a frame, file <path>`; under `--d3d-discard`, `runs discarded`; a window never reached: `scene <w>: not reached`.
- CLI: `--scene-windows <windows>`, both hosts, any mode (the same windows syntax as `--thread-census`).

- [ ] **Step 1:** Write the failing tests (synthetic totals; the file captured at the window's first frame; frames and ticks; draw totals from a recorded indexed draw and a non-indexed one; the last opened file after a file open, unchanged by a directory open or a failed open; CLI).
- [ ] **Step 2:** Implement. The render thread reads the published totals and the tick at `frame_presented`; a window's edges are therefore within the queue's two frames of the game's Swap, which the 10% match rule absorbs.
- [ ] **Step 3:** README. Tests. Commit.

### Task T0a.7: the pacing line's tick field

**Files:**
- Modify: `host_common/frame_stats.{h,cpp}`, both boots, `README.md`
- Test: `tests/host_common/test_frame_stats.cpp`

- [ ] **Step 1:** Test: with a tick reader the line ends `, tick <k>` (after `game <T> ticks/s` when the hook is installed); without one, or before the game object exists, the line is unchanged.
- [ ] **Step 2:** Implement with `read_game_tick()` (Task T0a.1). Device scripts keep parsing `frame (\d+): ([\d.]+) fps`.
- [ ] **Step 3:** README. Tests. Commit.

### Task T0a.8: the committed routes in `integration_native`

**Files:**
- Modify: `tests/integration/test_native.cpp`, `tests/CMakeLists.txt` (`integration_native`'s timeout)

- [ ] **Step 1:** Add `TEST_CASE("native: the free-roam and stage routes match the hybrid host's --recompiled all run (spec M18-D3, D1)")`: for `garage_free_roam.txt` (`--run-for 160`) and `dogenzaka_stage.txt` (`--run-for 425`; T1's `rokkaku_stage.txt` stayed in the garage and is `garage_skate.txt` now, spec M18-D0), from the warm snapshot `warm_snapshot()` makes (`jsrf.exe` with `new_game.txt`, as T1's runs), the hybrid host's `--recompiled all` run with every decompiled function on, then jsrf-native's with `--hash-compare` and `--scene-windows` (`t3600-4400` and `t24300-25300`). Checks: both exit 0 with `run-for elapsed`; no divergence; at least 9,000 and 25,000 frames; the stage window's draws a frame exceed free roam's. The per-run timeouts are 900 s and 1,800 s; `integration_native`'s is 4,200 s (the whole test took 1,253 s on 2026-10-18).
- [ ] **Step 2:** Run `ctest -R integration_native` on `win-x86-debug` with `JSRF_XBE` and the x64 build's jsrf-native; expect PASS. Commit.

### Task T0a.9: verification

- [ ] Both presets with `-Xbe`, each in its own PowerShell process, with `JSRF_PSP2CGC`; full `jsrf_tests` and ctest with `JSRF_XBE` set, integration tests included.
- [ ] `JSRF_PORTABLE_BUILD=$HOME/.cache/jsrf-portable-m18-t0a bash scripts/portable_check.sh` in WSL.
- [ ] The Vita production build with the format-5 translation (`stageb.sh`), warning-free.
- [ ] The libgxm shim test (`tests/cmake/vita_gxm`) on the desktop.

### Task T0b: base on the device (devkit owner)

Base is the build at T0a's end with D5a merged (M18-D0 "Arms"). Every run: `--renderer gxm --gxm-strict-bank`, Console Size (DevKit Size reported beside it), 444/222/222/166 MHz, release libgxm, no probes, no hashing, after a reboot, interleaved in one session.

- [ ] **Step 1 (T1's device check):** `garage_free_roam.txt` and `dogenzaka_stage.txt` run to their end in deterministic mode with `--hash-compare` against the PC's hash log (jsrf.exe `--recompiled all`, every decompiled function on).
- [ ] **Step 2 (signature reference):** On the PC, the hybrid host's deterministic run of each route with `--scene-windows` gives the reference signature of each window. Check that it tells title, talk, free roam and stage apart; if not, find one guest word on the hybrid host that does and log it (M18-D0).
- [ ] **Step 3 (runs a-d, per route):** with `--catch-up 1`, on fast_route213, attract (`none.txt`), `garage_free_roam.txt`, `dogenzaka_stage.txt`, every run with `--scene-windows` and `--thread-census` over the route's windows and `--gxm-scope-windows` over its frame windows:
  - a: `--game-phase-timers` against none, five pairs;
  - b: `--game-phase-timers --d3d-discard`, three runs;
  - c: b plus the scratch helper on CPU2 (scratch build), three runs;
  - d: census and Razor CPU samples (no scopes) with the timers, three runs.
- [ ] **Step 4 (run e and S15, scratch builds):** run e's counts per tick; S15's push microbenchmark at ring sizes 256 KiB to 2 MiB.
- [ ] **Step 5 (σ):** base's run-value σ per goal window from run a's off arm; the sign rule per window (M18-D0 rule 3) goes in this plan before any mechanism's first device run.
- [ ] **Step 6 (gates):** the analysis script turns the logs into G1, G2a's inputs, G3's per-item costs, G4's ranking and G5's first ceiling. Record everything in `notes/<date>-m18-game-thread-profile.md`. Stop where a gate says stop (M18-D1).

The harness (outside the repository, `C:/Users/jaylo/jsrf-wt/m18-t0a.out/harness/`): `t0b-runs.md` (the run list per window), `go-m18.ps1` (one run; extends `gxm-fastpath.out/harness/go.ps1` with the route, the windows and the arm's options), `series-m18.ps1` (interleaved series with a reboot first), `m18_analyze.py` (signature check, medians and spread per window and arm, σ, X and X_direct, I_c, the census, G1, and G2a's and G5's inputs).

---

## Phase 1: remove work, then decide on moving it (to be detailed when reached)

### Task T2a: D4a items that pass their run-e prediction

- Each item is one sub-task, built only when run e predicts at least E in a goal window, and kept only by pass rule 3 in its named target window (M18-D4a).
- **Dedupe** brings D4.3's guest-range kernel hook (`xkrnl` calls a host-registered function at service entry, before any kernel lock), the write-open state (D4.4 item 1) and the tick check (D4.4 item 2, through xapi's QPC replacement), then within-frame raw-run dedupe keyed by (stream Data, lo, hi, stride), reset at Swap and at the tick check, with the bounded multi-producer event log for hooks on other threads, `--dedupe-check`, and the tracer gate over reused runs.
- **Allocation-free `VertexDrawData`**: a per-recording pool reset at Swap (`libs/rhi/src/vertex_payload.cpp:142-180`).
- Tests: doctests for invalidation by each event (foreign ones included); frame lists from the pool byte-identical to base; probes and hash logs identical to base with dedupe on; `--dedupe-check` with 0 mismatches.
- Device: A-B per item in its target window; the plan records each target window's σ and sign rule first.

### Task S14: the recorder spike (scratch, never merged)

- On base plus the landed D4a items: `record_draw`'s run appends, gathers and NV2A compaction deferred to a helper thread through an SPSC queue, drained at Swap; the front reserves each range with `allocate`. Two arms, lazy and eager (S15's ring size), D5's layout, no fences.
- Five or more interleaved pairs per arm against base in gameplay, heavy, free roam and the stage, with the census and the helper's tail at Swap. G2b and G5's second evaluation follow.

### Task T3: threads, priorities and cores (M18-D5)

- `xplat_thread_create_placed`, `xplat_thread_set_priority_of`, xkrnl's `host_priority` by role, the Vita render thread that `main` creates (`--thread-layout default|m18`), SDL audio's get-callback setting its own priority, the thread log line.
- Tests: role-mapping doctests; `KeQueryBasePriorityThread` unchanged by the layout; the callback's priority and UID on a desktop stand-in.
- Device: the layout against today's (rules 2 and 5), the game on CPU0 and on CPU1, in one build; the thread log matches the table; the render thread's pad, touch and display.

---

## Phase 2: the recorder (only past G2b; to be detailed when reached)

### Task T2: the split, `inline` and `deferred` (M18-D4.1-D4.3, D4.4 items 1-3)

- The front and the back, the ownership table, `xd3d8_back` (its include path holds no xmem, xkrnl or shadow header; a CMake test checks it), the views, the captures and the eager texture marks, the staging and job rings, the back's once-set and message ring, its private allocator, the fences, and the hook, write-open state and tick check unless T2a built them.
- Tests: D4.9's doctests that `inline` and `deferred` exercise; byte-identical hash logs, probes and frame lists against base on the six routes, in `inline` and in `deferred` under both policies, plain and with `--skip-draw-every 2` and `3`.
- Device: `inline` against base (rule 2).

### Task T4: the recorder thread (M18-D4.4 items 4-5, D4.5-D4.9)

- `--d3d-recorder thread`, the D4.6 handshake with its counters, the priority boost, and for lazy the tracer report and `--d3d-recorder-check`.
- Tests: D4.9 in full, the stress test on x86 and ARMv7 (qemu), the planted lost wake, the boost's interleavings.
- Device: `thread` against `inline` with D5 on (pass rule 3); check runs with 0 mismatches; the D10 counters at 0.

---

## Phase 3: runtime, ports and compilation (to be detailed when reached)

### Task T5: runtime costs past G3 (M18-D7)

- Emulated TLS through TPIDRURW (after the ELF scan), host crossings and specialized entries, barriers; each item only past G3 (0.3 ms a tick in a goal window), A-B each.
- T5.2, the x87 operand helpers (spec M18-D7): inline integer exponent tests, the rule outlined and cold, FST/FSTP through the function's `Memory`; `TRANSLATION_FORMAT` 6.
- T5.3, indirect-call dispatch (spec M18-D7): `game::recomp::call_indirect` took 2.38 ms of heavy's tick and 1.63 of the
  stage's (10,942 and 8,845 calls at 0.22 and 0.18 µs, the T6 profile). Done as: the indirect-call table
  (`game/recomp/runtime.h`), a hash table over every dispatch entry that `set_dispatch` builds, whose buckets hold the
  entry's address and a pointer to its slot (so every call reads the live slot); each translated indirect call and
  jump checks its target's home bucket inline and calls from the site (`call_indirect_at_site`), and a miss goes
  through `call_indirect`'s search, then `call_external`. `JSRF_RC_CALL_INDIRECT` reads its operand before it pushes
  the return address. `TRANSLATION_FORMAT` 7.
  - [x] Step 1: count the sites and targets: the T6 counting build's counts (by target and return address) hold for
    this base, since the first wave changed no indirect call site; the translation's 5,285 indirect calls and 678
    indirect jumps.
  - [x] Step 2: the failing tests: the translator test of the macros, the fixture `call_below_stack` (fails with format
    6's push-first macro), the fixture tests of a live override at an indirect site and of a target with no entry,
    and the dispatch tests of every address (calls included), shared and wrapping home buckets, address 0, and the
    table's capacity.
  - [x] Step 3: the table, the macros, `tests/recomp/generated/` regenerated; `tools/dispatch_bench` times whole calls.
  - [x] Step 4: unit tests on both presets, `integration_native`, `integration_recomp`, `integration_diff`, the
    remaining routes by hand (fast_route213, save_game), `--recompiled all` and `--ab recompiled` on fast_route213 and
    the stage, the portable check, Linux GCC and Clang, the Vita build (the spec has the results).
  - [ ] Step 5 (device): first the exactness check the PC cannot make, since the hybrid host's runs do not reach
    T5.3's code and the ARMv7 sites have run only in the fixtures: the frozen SELF
    (`m18-dispatch.out/selfs/dispatch/`) writes a deterministic hash log of fast_route213 (or dogenzaka_stage) equal to
    77060b1a's SELF's. Then the whole-tick A-B against 77060b1a's SELF in the stage, heavy beside it (pass rule 3),
    after a reboot and with an ABA control. The decision rests on the game thread's ms a tick only, never on the
    profile's `call_indirect` line, which falls once the hit is inlined into the callers whatever the tick does; M16's
    dispatch cache halved that line with no frame-rate gain (spec M18-D7's T5.3 caveats). Talk and free roam are below
    G3 and are reported only. If the text costs more than the lookups save, try the spec's remedies (an out-of-line
    table-jump default, format 8; a MOVW/MOVT multiplier; 2^14 buckets) before dropping the item.
  - Merging with T6.2 and T6.5 (for the integrator): `claude/wt-m18-taskwalk`'s `Calls::indirect` pushes the return
    address and then reads its target, under a comment that cites `JSRF_RC_CALL_INDIRECT`'s order, which format 7
    reverses; `claude/wt-m18-billboard` calls `call_indirect` out of line. `git merge-tree` finds no textual conflict,
    so on the combined tree read the target before `push_return` (or fix the comment), switch both ports to
    `call_indirect_at_site` as their steps below say, and rerun `integration_native`, save_game included.

### Task T6: decompiles and native hot paths by ranking (M18-D8)

The ranking is `docs/superpowers/notes/2026-10-18-m18-t6-profile.md` (run d's device samples, placed by the PC's call
chains and priced by the PC's crossing counts). Section 7 there gives each port's share, its local estimate and its G5
planning value; this section turns the first five into tasks. The largest single cost the profile finds is the host
crossing of a translated function into a decompiled row (0.36-0.42 µs, 30,163 a tick in heavy and 32,544 in the stage),
so decompiling a crossing-dense caller, which then calls its rows as C++ functions, comes first; native hot paths
follow where the subtree makes indirect calls a decompile cannot.

**Rules for every T6 sub-task.**

- **Starts now.** The ports touch `game/`, `game/overrides/`, `game/hybrid/src/` and `host_native/runtime/` only; the
  recorder (T2-T4) touches xd3d8 and rhi. Code, tests, A/B and `integration_native` need nothing from T4. The device
  A-B runs on the newest landed build (the recorder's, once T4 lands), the port against the build before it.
- **Decompiles** follow AGENTS "Decompiling game code" in full: bottom-up (`tools/decomp_frontier.py` lists each one
  as closable before its task starts), portable C++17 in the area's directory, an Xbox-layout struct for every record
  read, cited addresses, the row in the area's `.inc` with its bytes and footprint, the table tests' counts
  (`tests/game_hybrid/test_replacements.cpp`, the total in `tests/native/test_guest_calls.cpp`), the x87 rules (M9-D6,
  M10).
- **Native hot paths** follow AGENTS "Recompiling game code", "Native hot paths install like the four of spec
  M16-D16": entries through `game::recomp::dispatch_entries()`, the original's RET n checked there, the body installed
  with `native::override_with_function`, decompiled helpers bound by `run_unobserved_typed_game_row` after a startup
  `game_row_matches` check, translated helpers through their slots read at each call, a null write hook required, skip
  (installed = false) when a helper row is not the selected one or another override owns the slot, one log line. The
  body is a template over its call policy, tested with a fake policy over hand-built records like
  `tests/native/test_model_walker.cpp`; the differential proof against the translation stays outside Git (it is game
  code), as M16's did.
- **Checks, each task:** its unit tests on both presets; `--ab <rows> --ab-every 1` in deterministic mode from the warm
  snapshot over `fast_route213.txt` (heavy) and `dogenzaka_stage.txt` (the stage), every row compared and no exit code
  5 (decompiles); `integration_diff` with `--stack-scrub` (decompiles); `integration_native` (both forms); the
  portable check in WSL (decompiles); the Vita build with the format-5 translation, warning-free.
- **Device A-B:** M18-D0's method (reboot first, at least five interleaved pairs, Console Size, the scene signature
  checked), `--catch-up 1`, the port's target window named below; the window's σ comes from the first session's base
  runs and its sign rule is written here before the port's first pair. Heavy is reported beside every A-B (the user's
  ruling of 2026-10-18 names it the game-thread target that remains); the decision is pass rule 3 in the target window.
  A port whose predicted gain in its goal window is below E (T6.3, T6.4) is measured in one arm with T6.1, and one
  Razor capture (the run-d harness) confirms its own samples left.
- **Expected gains** are the note's: "removed" is the local estimate, "G5" the planning value (10% of the share,
  [facts §6]). Section 7 of the note sums the seven candidates to 13.2 ms of share in heavy (9.7 removed, 1.3 G5) and
  15.6 in the stage (10.4 removed, 1.6 G5).

#### Task T6.0: the Razor CPU sync in the GXM renderer

A Razor CPU capture stops only at `sceRazorCpuSync()`; the M17 renderer under Razor makes only the GPU heartbeat, so a
capture of a gxm build times out (the note, section 9). T6's profile checks need captures.

- Modify: `libs/rhi/src/gxm/m17/vita/display_vita.cpp` (under `device.razor.active()`, `sceRazorCpuSync()` before
  `sceGxmPadHeartbeat`, once a displayed frame), `libs/rhi/src/gxm/m17/vita/razor_vita.{h,cpp}` if the declaration
  belongs there, the libgxm shim's SDK subset (`tests/cmake/vita_gxm/`, regenerated with `generate_shim.py`).
- Test: the shim records `sceRazorCpuSync` before `sceGxmPadHeartbeat` in a Razor-active present and neither in a
  plain one (`tests/cmake/vita_gxm`).
- [x] Step 1: the failing shim test. [x] Step 2: the call. [x] Step 3: the shim test on the desktop, the Vita build
  with `JSRF_VITA_RAZOR=ON` and `OFF`. [x] Step 4: commit.
- Done as (ruling): the device takes libperf's frame call beside its start and stop, `DeviceOptions::profile_frame`
  (default `xplat::profile_frame`, which calls `sceRazorCpuSync`, in a `JSRF_VITA_RAZOR` build), so the declaration
  stays in xplat and the shim's SDK subset is unchanged; the shim test passes a fake that records where in the call
  list it ran (after the frame's last `sceGxmEndScene`, before `sceGxmPadHeartbeat`, once each frame) and checks that a
  device not under Razor never calls it. Review fix: only a CPU-capture build defaults the three hooks to xplat's; a
  GPU-timing build (`JSRF_VITA_RAZOR_GPU_TRACE`) makes no libperf call and no `sceRazorCpuSync`, as the README's
  GPU-timing rule and the GLES2 path require (`choose_profile_hooks` in razor_vita.h, with its own shim test).

#### Task T6.1: the collision-tree transform (decompile; target window: the stage)

`0x0001D940` (15 B: replaces its argument by the pointer it holds and tail-jumps) → `0x0001D7B0` (85 B: per node push,
`translate_by` the node's +0x00, `rotate_xyz` its +0x0C with EDX 0, `scale_by` its +0x18, `0x0001B3A0` on its record
at +0x24, recurse into the first child at +0x28, pop, next sibling at +0x2C) → `0x0001B3A0` (92 B: flips the record's
buffer index at +0x18 to `(index - 1) & 1`, `transform_point`s the record's count (+0x28) points from +0x1C into the
buffer at +0x20 + 4 × index, then `0x00017CC0` on them) → `0x00017CC0` (202 B: the bounding box of N points into six
floats, `min_float` and `max_float` per axis). With the two other bounding-box helpers that call only `min_float` and
`max_float`, `0x00017A50` (155 B, two points) and `0x00017BC0` (252 B). 11 object methods call `0x0001D940` (heavy's
and the stage's `0x000AD7C0` among them); `0x00017CC0` has 12 more callers, which gain too.

Share (ms a tick): stage 5.04, heavy 5.40, gameplay 0.07, free roam 0.01; removed (estimate) 4.64, 5.01, 0.06, 0.01;
G5 0.50 in the stage, 0.54 in heavy. Row crossings it removes: 11,390 a tick in the stage (9,073 of them
`0x00017CC0`'s), 11,132 in heavy.

**Files**
- Create: `game/src/collision/tree.cpp` (the six functions), `tests/game/test_collision_tree.cpp`
- Modify: `game/src/collision/collision.h` (the record: box at +0x00, 24 bytes; buffer index +0x18; source points
  +0x1C; two point buffers +0x20, +0x24; count +0x28. The tree node: translation +0x00, angles +0x0C, scale +0x18,
  record +0x24, first child +0x28, next sibling +0x2C; every offset asserted), `game/src/collision/README.md`,
  `game/overrides/collision.inc` (six rows), `game/hybrid/src/footprints_support.{h,cpp}` (two footprints below),
  `tests/game_hybrid/test_replacements.cpp` and `tests/native/test_guest_calls.cpp` (counts), `game/CMakeLists.txt`,
  `tests/CMakeLists.txt`

**Rows** (conventions from the disassembly; check each caller for registers read after the call before writing it):
`STDCALL 0x00017CC0` (box, points, count; RET 0xC), `STDCALL 0x00017A50` (box, a, b; RET 0xC), `STDCALL
0x00017BC0` (box, a, b, c; RET 0x10), and `0x0001B3A0`, `0x0001D7B0` and `0x0001D940` as `STDCALL` too (ruling: they
are thiscalls on the world that never read ECX, only pass it on to each other and to `0x00017CC0`, which overwrites it
before reading it, so they bind as `collision::free_block` does; RET 4). Footprints:
`object_at_argument<0, 24>` for the three box helpers; `collision_record_points` (the record's bytes 0x00-0x1B and the
buffer the new index selects, count × 12 bytes) for `0x0001B3A0`; `collision_tree` for `0x0001D7B0` and `0x0001D940`
(each node's record and buffer through `each_or_clusters`, the walk bounded by depth and node count so a looping tree
overflows the footprint; and the matrix stack's cells from the next one to the deepest push, as `next_matrix` names
one cell).

- [x] **Step 1:** the failing tests: the box of one, two and 33 points against hand-worked values, with points whose
  coordinates tie and a NaN coordinate, where `min_float`'s and `max_float`'s operand order decides; count 0, a null
  box and null points leave the box untouched (`0x00017CC0`'s early outs at 0x00017CC7-0x00017CDF); count 1 copies the
  point into both corners; the buffer index flips 0 → 1 → 0 and the points land in the selected buffer, transformed by
  the current matrix; a three-level tree with siblings visits nodes in the original's order (children before the next
  sibling), leaves the matrix stack where it found it, and writes each record's box; the entry's dereference.
- [x] **Step 2:** implement bottom-up: `0x00017CC0`, `0x00017A50`, `0x00017BC0`, then `0x0001B3A0`, `0x0001D7B0`
  (recursion as a C++ call), `0x0001D940`; run `tools/decomp_frontier.py` between them. Rows, footprints, counts.
- [x] **Step 3:** tests on both presets; `--ab` over the six rows on both routes; `integration_diff`;
  `integration_native`; the portable check; the Vita build. Review ruling: `move_tree_at`'s A/B compares only its
  stub (the walk under it stays replaced, and nested calls are not compared), so the walk is A/B'd as `move_tree` with
  `-collision::move_tree_at` in a `--replacements` file (457,261 comparisons over the stage route; the note, section
  11).
- [x] **Step 4:** commit (one commit per function or per pair, bottom-up). The unit tests found that MSVC x86 folds
  `math::min_float` and `math::max_float` into MINSS and MAXSS with their operands reordered, which take the other
  operand on a tie of signed zeros; both now choose through the bits (a commit of its own before T6.1's).
- [ ] **Step 5 (device):** the stage, the build before against this one; heavy reported beside it; with T6.3 and T6.4
  in the same arm when they have landed.

#### Task T6.4: the gamma ramp (decompile; target window: gameplay)

`0x00151DD0` (654 B, STDCALL, RET 0x10; a vtable method at 0x001E1284, run from the main loop outside the update and
the draw): from its two float arguments (the second and third: a slope and an offset added to every entry; x87,
`math::clamp_float` to 0-255, `math::truncate_float`, `math::clamp_int`) it builds a 256-byte ramp and copies it into
the R, G or B table, or all three, by its fourth argument (1-4) into the structure at its first (+0x4, +0x104,
+0x204). Three ramps a tick in every window: 1,536 row crossings a tick.

Share: 0.84 heavy, 0.76 stage, 0.88 gameplay, 0.88 free roam; removed 0.67-0.79 in every window; G5 0.08-0.09.

- Create: the function in `game/src/draw/` (or a `gamma` area if `draw` does not fit; README either way),
  `tests/game/test_gamma_ramp.cpp`. Modify: the area's `.inc` (one row, STDCALL), the table counts, a footprint
  `bytes_at_argument<0, 4, 0x300>` narrowed by the channel argument (1, 2, 3 or 4).
- [x] Step 1: failing tests: each channel argument's tables; contrast and brightness at 0, at the x87 comparison
  boundaries the original tests (`fcomp` with `test ah, 0x41`, `0x44`, `1`: map each by its condition bits, M10-D4),
  and values that round differently at 53 bits and at 24; the ramp's clamp at 255.
- [x] Step 2: implement (x87 values kept as `double`, stored dwords as `float`, M9-D6). [x] Step 3: the checks above.
  [x] Step 4: commit. [ ] Step 5 (device): with T6.1's arm; gameplay is its own window (4.2% of the game thread).

#### Task T6.3: the colour packers and `0x00150D90` (decompile; target window: the stage, heavy beside it)

`0x001560C0` (81 B) packs three floats, `0x00156050` (107 B) four, each times 255.0 (`0x001C4CCC`) and rounded by
`math::round_float`, into a D3DCOLOR (RGB and ARGB, no clamp). `0x00150D90` (270 B, STDCALL, RET 0x10; an indirect
target of the material code) selects a record of the table at `*(0x00264D4C)` (0x50 bytes a record) and packs one of
its colours into the dword at its fourth argument by its third (seven branches). The packers' other callers
(`0x00152E90`, `0x00154560`, `0x00155150`) keep one crossing a call.

Share: 2.03 heavy, 0.62 stage, 0.16 gameplay, 0.31 free roam; removed 1.53, 0.47, 0.12, 0.24; G5 0.20 in heavy. G4
holds in heavy only (2.2% of its game thread), so this task is kept by heavy's A-B unless the stage's resolves it.

- Create: the three functions in `game/src/draw/`, `tests/game/test_colour_pack.cpp`. Modify: the area's `.inc` (three
  rows: the packers with `footprints::nothing`, `0x00150D90` with `bytes_at_argument<3, 0, 4>` after Ghidra confirms
  every branch writes only that dword), the counts. Ruling: two branches write more (selector 0x20 five dwords, 0x100
  the record's 0x44 bytes), so `0x00150D90`'s footprint is selector-dependent (`material_colour_written`: 4, 0x14 or
  0x44 bytes, nothing for an invalid selector); its other selectors are 1, 2, 4, 8 and 0x10.
- [x] Step 1: failing tests: channel order and shifts; values whose ×255 rounds to even (round_float's `cvtss2si` under
  the default MXCSR); negative and over-255 values (no clamp: the bits the original's OR leaves); each of
  `0x00150D90`'s branches and its return of 0. [x] Step 2: implement packers, then `0x00150D90`. [x] Step 3: the
  checks. [x] Step 4: commit. [ ] Step 5 (device): with T6.1's arm.

#### Task T6.2: the billboard group (native hot path; target window: the stage)

`0x000C3A60` (224 B, THISCALL, RET 4: three passes over the child list at +0x44, next at +0xC8, with the renderer's
render-state calls between them through `*(0x00251D6C)`'s vtable +0x128; per child push, its method +0x30, +0x38 or
+0x3C, pop), `0x000C2FE0` (211 B, RET 0; the +0x30 method 466 of heavy's 474 child calls a tick reach, and 816 of
the stage's 821: `translate_by` +0x4, `0x000C29C0`, then `rotate_y` and the shared model's +0x14 draw by level),
`0x000C29C0` (217 B, RET 4: `transform_point` of the child's centre, `math::absolute` of its depth, the renderer's
sphere test +0x9C, `0x00153C50`, and the level).

Share: 3.44 stage, 2.24 heavy; removed (estimate) 1.79, 1.17; G5 0.34, 0.22. Row crossings 4,096 a tick in the stage,
typed after the port; indirect calls stay.

- Create: `host_native/runtime/billboard_group.h` (the three bodies over a call policy),
  `host_native/runtime/billboard_group_install.{h,cpp}`, `tests/native/test_billboard_group.cpp`,
  `tests/native/test_billboard_group_install.cpp`. Modify: `host_native/boot.cpp` (install after the four, with its
  line `native billboard group: 0x000C3A60 with <n> selected typed helpers`), `host_native/CMakeLists.txt`,
  `tests/CMakeLists.txt`, README (the boot's lines).
- Helpers: typed `matrix::push`, `pop`, `translate_by`, `rotate_y`, `transform_point`, `math::absolute`; the children's
  methods, the renderer's +0x128 and +0x9C and the model's +0x14 through `call_indirect_at_site` (T5.3), the target
  read before the return address is pushed, as the generated macro does; `0x000C29C0` called from `0x000C2FE0` through its slot, read at each call (the
  native body when this install owns it).
- [ ] Step 1: failing tests with a fake policy: the three passes' filters (`+0x30 & 2`, `+0x4C == 2`, the depth test
  against `0x001CCA24`), the render-state calls' arguments and order, the per-child stack effects; the install's skips
  (a helper row not selected, a slot owned by another override, a write hook) and its RET checks (4, 0, 4).
  [ ] Step 2: implement. [ ] Step 3: tests, `integration_native`, the Vita build. [ ] Step 4: commit.
  [ ] Step 5 (device): the stage; heavy beside it.

#### Task T6.5: the task-tree traversals (native hot path; target window: the stage)

`0x000110A0` (372 B, the draw walk: push, the task's +0xC method, pop, recursion; small helpers `0x000129D0`,
`0x00012A00`, `0x000131A0`, `0x000129F0`), `0x00011070` (47 B, the update walk: `load_identity`, the task's +0x4
method, recursion) and `0x00011D00` (157 B). The stage walks 1,359 tasks a tick in the draw (`0x000110A0` alone is
1.76 ms of translated time there) and 746 in each update walk.

Share: 4.77 stage, 0.97 heavy, 0.29 gameplay, 0.38 free roam; removed (estimate) 2.35, 0.50, 0.15, 0.19; G5 0.48 in
the stage.

- Create: `host_native/runtime/task_walk.h`, `task_walk_install.{h,cpp}`, `tests/native/test_task_walk.cpp`,
  `tests/native/test_task_walk_install.cpp`. Modify as T6.2. The small helpers: decompile them first if
  `tools/decomp_frontier.py` closes them (they are listed closable), so the walk binds them as typed rows.
- [ ] Step 1: failing tests over a hand-built task tree (children, siblings, the flags the walk tests, recursion depth,
  matrix-stack balance); install skips and RET checks. [ ] Step 2: implement. [ ] Step 3: tests, `integration_native`,
  the Vita build. [ ] Step 4: commit. [ ] Step 5 (device): the stage; heavy beside it.

#### Waiting candidates

T6.6 (the keyframe update `0x000B45A0`, `0x000B46E0`: 0.63 ms share in the stage) and T6.7 (the mesh draw glue
`0x00159650`, `0x00155F40`, `0x00155FE0`: 1.17 in heavy, 0.38 in the stage) are below G4 in every goal window. They
are re-ranked after T6.1-T6.5 land, from a new run-d capture of each window (the run-d harness with T6.0's sync).

### Task T7: profile-guided compilation (M18-D6)

- S16 probe first; `JSRF_VITA_PGO=generate|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os|o2`, `JSRF_VITA_LTO`; training on deterministic and normal-mode runs merged with `arm-vita-eabi-gcov-tool`; `tests/cmake/vita_pgo/`. The device hash log against the PC's; A-B per arm.

## Phase 4: acceptance

### Task T8: M18-D0 on the final build

- D0's runs on the final build; README, AGENTS (D10's changes), the spec's status; the full suite on both presets, the portable check, the Linux and Vita builds; the whole-branch `sdd-reviewer` review.
