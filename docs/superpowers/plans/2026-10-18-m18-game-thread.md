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

### Task T6: native hot paths by ranking (M18-D8)

- G4's candidates after D4 (or after G2b rejects it), one sub-task each, under AGENTS' native-install and decompile rules, A/B and `integration_native`; kept only on a whole-frame gain.

### Task T7: profile-guided compilation (M18-D6)

- S16 probe first; `JSRF_VITA_PGO=generate|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os|o2`, `JSRF_VITA_LTO`; training on deterministic and normal-mode runs merged with `arm-vita-eabi-gcov-tool`; `tests/cmake/vita_pgo/`. The device hash log against the PC's; A-B per arm.

## Phase 4: acceptance

### Task T8: M18-D0 on the final build

- D0's runs on the final build; README, AGENTS (D10's changes), the spec's status; the full suite on both presets, the portable check, the Linux and Vita builds; the whole-branch `sdd-reviewer` review.
