# M18 Game Thread to 60 fps Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans (the main session executes inline, AGENTS "How work is organised") or superpowers:subagent-driven-development for a task handed to a worktree batch. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** The game thread to 60 fps shown in gameplay and full game speed with catch-up in gameplay, the garage, free roam and garage skating (and the stage, once a route reaches one), on the Cortex-A9, measured first and built lever by lever behind gates.

**Architecture:** T0a committed the instruments (thread census, GPU-limit signals, game phase timers, a recording-discard mode, audio counters with the ADX server's wake latency, a scene signature, the pacing line's tick) and put the two T1 routes into `integration_native`. T0b measured base on the devkit until the user stopped it and ruled for the recorder (2026-10-18; `notes/2026-10-18-m18-t0b-profile.md`). T2a removes two costs, T3 places the threads, T2 splits xd3d8 into a front that decides and a back that produces from an immutable package (eager capture), and T4 runs the back on its own thread, one frame behind at most. Each mechanism is kept only by pass rule 3 (or, for an enabler, rules 2 and 4).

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
- **The recorder keeps every frame list.** From T2a.0 on, every T2 and T4 sub-task leaves the hash logs and frame digest logs of T2a.0's baseline byte-identical (`identity.ps1`), in every mode the sub-task has built. A difference is a defect of that sub-task, found with the first differing frame, never re-baselined.
- **The back reads only its packets.** Nothing under `libs/xd3d8/back/` may include xmem, xkrnl or the front's `libs/xd3d8/src`; the include fence (T2.1) fails the build otherwise. A packet holds values and views; it names a host object only when the object never changes and outlives the packet (spec M18-D4.4).
- **Worktree and device.** One worktree for the workflow (`C:/Users/jaylo/jsrf-wt/recorder`, branch `claude/wt-recorder`), `git -c diff.ignoreSubmodules=all`; WSL builds under `$HOME/jsrf-builds/recorder-<name>` or `$HOME/.cache/recorder-<name>`; deterministic runs from copies of `C:/Users/jaylo/AppData/Local/Temp/jsrf_lockstep_warm_77072`; the devkit through its lock (`jsrf-devkit.lockdir`, one owner at a time) and the measurement note; frozen SELFs in `C:/Users/jaylo/jsrf-wt/recorder.out/selfs`; the format-4 bank `C:/Users/jaylo/jsrf-wt/m17-probes.out/bank/game-f4r/gxm-bank.bin` while no emitter-digest input changes.

## Review Focus

- **A wait attributed to the wrong holder.** `FrameQueue::wait_stats()` splits the game's acquire waits by who held the oldest outstanding recording while the game waited. A wait that starts while the render thread executes and ends after D5a has parked that recording must be split between "executing" and "gpu fence". Test "an acquire wait is split by the holder over time" in `tests/rhi/test_frame_queue.cpp`.
- **A window that never closes, or closes on a tick the frame lines skip.** The census and the scene signature open a window at the first presented frame whose frame (or tick) reaches its first, and close it at the first that reaches its last. Catch-up 3 presents one frame in up to three ticks. Tests "tick windows open and close on the first frame at or past their bounds" and "a window the run never reaches says so".
- **An instrument that changes the game.** The hash compare of `integration_native` runs jsrf-native with `--scene-windows` against the hybrid host's run without it (Task T0a.8).
- **The display queue's backlog read as GPU time.** The submit-to-fragment time is taken at the display-queue callback, which libgxm calls after the frame's fragment work and after the previous entry's flip. A frame whose callback found the display thread still busy with the previous entry is counted as display-bound, not as a GPU sample. Test "a callback right after the previous flip is display-bound" in `tests/rhi/test_gxm_gpu_limit.cpp`.
- **A decision moved to the wrong point.** The front must make each of today's decisions where today's code makes it: the frame's open where today's code first calls `frame()` in the call (a vertex-program draw opens it before its refusals, because `record_program_vertices` takes `frame()` as an argument, `draw_recorder.cpp:318`), the pipeline's unmapped flag at `prepare`, the pixel key where `cached_pixel_half` computes it, the binds in `submit`'s stage order, the feedback skip after the earlier stages' binds and the draw's appends. Tests in `tests/xd3d8/test_draw_plan.cpp` (T2.5).
- **A refused draw that still changed the back's state.** A vertex-program draw refused after `write_viewport_constants` must still apply the viewport constants on the back, or every later `VertexDrawData` carries another generation. Test "the vertex-constant generation after a refused vertex-program draw equals today's" (T2.5).
- **A packet that is not self-contained.** A pointer into front state or guest memory kept past its call. `deferred` mode runs every packet a frame late; the planted test of T2.7 proves the identity runs catch it.
- **Texture commands out of order.** A draw's texture packets go before its draw packet, in today's stage order; the arena is unchanged because texture updates keep their bytes outside it. Tests in `tests/xd3d8/test_texture_cache.cpp` and `tests/rhi/test_frame_list.cpp` (T2.4).
- **A lost wake, a wrong boost.** The handshake's check points, the skipped-post records and the boost's count are the parts a missing fence or a race breaks. Tests in `tests/xd3d8/test_handshake.cpp` and `test_priority_boost.cpp` (T4.1, T4.2).

---

## Phase 0: instruments (T0a, PC) and base measurement (T0b, device)

T0a is done (on main at `da091d8`); its tasks stay below as built.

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

**Stopped by the user after nine runs** (2026-10-18). What ran, what did not, and every number are in `docs/superpowers/notes/2026-10-18-m18-t0b-profile.md`: S15, a calibration run and round 1 of runs a-c (steps 3-4 in part); run e as a PC dry run; no T1 device check, no σ (step 5), no gates beyond G1 (step 6). The steps below are as planned.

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

## Phase 1: remove work, and place the threads

On the user's ruling of 2026-10-18 (spec "T0b's outcome"), S14 and the gate G2b are skipped, and D4 is built with the
eager capture policy. Phase 1 first adds the frame digest log and records the baseline every later identity check
compares with (T2a.0), then lands the two D4a trims (T2a.1, T2a.2) and the thread placement the recorder needs (T3);
T3's device session also gives the σ every later sign rule needs. T2a and T3 touch different files and may run in
parallel once T2a.0 is in.

### Task T2a.0: the frame digest log, and the baseline

**Files:**
- Create: `host_common/frame_digest.h`, `host_common/frame_digest.cpp`
- Modify: `libs/xd3d8/include/xd3d8/xd3d8.h` (`set_frame_finished`), `libs/xd3d8/src/present.cpp` (calls it with each finished frame right before the push), `host_common/frame_record.{h,cpp}` (`serialize_frame_alone`), `host_common/cli.{h,cpp}` (`--frame-digest-log <file>`), `host_common/run_measurements.{h,cpp}` (opens the log; `set_up_measurements` now reports a failure), `host_common/CMakeLists.txt`, `host/boot.cpp`, `host_native/boot.cpp`, `README.md`
- Test: `tests/host_common/test_frame_digest.cpp` (new), `tests/host_common/test_cli_m18.cpp`, `tests/xd3d8/test_present.cpp`

**Interfaces:**
- `bool host::frame_list_digest(const rhi::FrameList&, uint64_t& digest, std::string& err)`: `rhi::gxm::m17::hash_bytes` over the bytes `--record-frames` writes for the frame itself (`host::serialize_frame_alone`: the bytes `serialize_frame_record` writes for a record with this frame, no start state and a zero identity, without copying the frame).
- `class host::FrameDigestLog { bool open(const std::filesystem::path& path, std::string& err); void add(const rhi::FrameList&); }` writes `frame <n> <16 hex digits>` per frame (`frame <n> none (<reason>)` for a frame that cannot be serialized), flushed per line, from whichever thread finishes frames.
- `void xd3d8::set_frame_finished(void (*)(const rhi::FrameList&))`: called on the thread that records, right before the frame is handed to the FrameQueue; null in normal runs. A setter of its own, like `set_swap_observers`, because `set_services` replaces the whole `Services` and `host::set_up_measurements` sets the hook after it.
- CLI: `--frame-digest-log <file>`, both hosts, `--deterministic` only (exit code 2 otherwise, or when the file's folder does not exist). Because the digest is taken before the FrameQueue, a frame the queue drops still has its line.

- [ ] **Step 1:** Write the failing tests: equal frame lists give equal digests, a one-byte arena change or a changed draw field a different one; the log's lines; Swap calls `frame_finished` once a frame, before the push; the CLI's refusals. Expect failures.
- [ ] **Step 2:** Implement. README: the option and its line.
- [ ] **Step 3 (the baseline, outside the repository):** on this task's build (base plus the digest log), from copies of the warm snapshot, deterministic, the six routes of spec M18-D0 rule 4 (fast_route213 whole, `none.txt` for attract, `new_game.txt`, `save_game.txt`, `garage_free_roam.txt`, `rokkaku_stage.txt`), each in two recording configurations: `--renderer null` (CPU vertex programs) and `--renderer null --gxm-identities <scratch>` (GPU vertex recording, the device's path). jsrf-native x64 plain, and jsrf.exe with `--skip-draw-every 2` and `--skip-draw-every 3` (hybrid-only options). Keep each run's `--hash-log` and `--frame-digest-log` in `C:/Users/jaylo/jsrf-wt/recorder.out/baseline/` with the command lines in its `README.txt`; a script `C:/Users/jaylo/jsrf-wt/recorder.out/identity.ps1 <build> <label>` (not committed) reruns every one of them on a build and compares each log with `cmp`, naming the first differing line. Commit.

### Task T2a.1: the `VertexDrawData` pool (M18-D4a item 1)

**Files:**
- Create: `libs/rhi/include/rhi/vertex_draw_pool.h`, `libs/rhi/src/vertex_draw_pool.cpp`
- Modify: `libs/rhi/include/rhi/vertex_payload.h` (`ConstantRows`; storage in the pool or a vector), `libs/rhi/src/vertex_payload.cpp`, `libs/rhi/CMakeLists.txt`, `host_common/frame_record.cpp` (`constants.assign(rows.begin(), rows.end())` where it copied the vector), `libs/xd3d8/src/device.h` (the pool, until T2.4 moves it into the back's context), `libs/xd3d8/src/vertex_program.cpp` (create through the pool), `host_native/vita/budget.h` (the pool's bytes in the heap ledger)
- Test: `tests/rhi/test_vertex_draw_pool.cpp` (new), `tests/rhi/test_vertex_payload.cpp`, `tests/host_common/test_frame_record.cpp` (unchanged expectations must still pass)

**Interfaces:**
- `class rhi::ConstantRows`: `data()`, `size()`, `empty()`, `front()`, `operator[](size_t)`, `begin()`, `end()` over `const std::array<float, 4>`; `VertexDrawData::constants()` returns it. Every reader keeps compiling unchanged, `libs/rhi/src/gxm/m17/uniform_plan.cpp` among them, so no emitter-digest input changes (`libs/rhi/cmake/gxm_build_identity.cmake`) and the format-4 bank `C:/Users/jaylo/jsrf-wt/m17-probes.out/bank/game-f4r/gxm-bank.bin` stays valid.
- `class rhi::VertexDrawDataPool`: `struct Sizes { size_t small_slots, full_slots; }`; `static constexpr size_t kSmallRows = 32, kFullRows = 192;` `explicit VertexDrawDataPool(Sizes)` reserves every slot at construction; `std::shared_ptr<const VertexDrawData> create_deferred(std::shared_ptr<const VertexProgramSnapshot>, const VertexConstantRegisters&, float width, float height, float depth_scale, std::string& reason, uint64_t constant_generation)` with `VertexDrawData::create_deferred`'s contract; `struct Stats { size_t in_use[2], peak[2]; uint64_t heap_fallbacks; }; Stats stats() const`.
- Threads: one producing thread at a time calls `create_deferred` (the game thread in `inline`, the recorder in `thread`); the last owner of a draw's data releases its slot from any thread. Each class keeps a lock-free free list (a Treiber stack) that any thread pushes and only the producer pops: no ABA, because a node is popped only by the producer and slots are never freed. `std::allocate_shared` with the pool's allocator puts the control block and the object in one slot; the constants go into a slot of their class. A draw whose rows exceed 192, or a class with no free slot, falls back to the heap and counts a fallback.

- [x] **Step 1:** (Done: 11 rows in 20,480 draws, 13 in 288, 192 in 414,099; peaks 212 small and 810 full on `rokkaku_stage.txt`, 162 and 701 on `fast_route213.txt`; `kVertexDrawPoolSizes{320, 1216}`, 4,096,000 bytes on the Vita; spec M18-D4a item 1.) Measure the rows a draw binds (a scratch counter, not committed): jsrf-native x64 deterministic with `--renderer null --gxm-identities <scratch folder>` (which turns GPU vertex recording on, `host_native/boot.cpp:724`) on `fast_route213.txt` and `rokkaku_stage.txt` from a copy of `C:/Users/jaylo/AppData/Local/Temp/jsrf_lockstep_warm_77072`: the histogram of `lowered().constants.size()` per NV2A draw, and the peak of live `VertexDrawData` (constructions less destructions). Record both in the ledger, and size `Sizes` as 1.5 times each class's peak (the M17 census's 244 NV2A draws a heavy frame, three recordings in flight, is the expected order: about 1,000 small slots). Put the pool's bytes in `budget.h`'s ledger comment.
- [ ] **Step 2:** Write the failing tests: `ConstantRows` over a vector and over pool storage gives the same `data()`, `size()` and elements; a pooled draw's constants equal the registers' bound rows; releasing the last `shared_ptr` returns its slot (in-use drops, peak stays); a draw of more than 192 rows and an exhausted class each fall back to the heap and count one fallback; a stress case of one producer and three releasing threads for 100,000 draws ends with every slot free and no fallback; a frame list holding pooled draws records the same frame-record bytes as one holding heap draws (`tests/host_common/test_frame_record.cpp`'s round trip). Run `jsrf_tests.exe -tc="*VertexDrawData*,*pool*,*frame record*"`; expect compile failures.
- [ ] **Step 3:** Implement. `vertex_program.cpp` calls the pool's `create_deferred`; the heap `create` and `create_deferred` stay for frame replay and tests. The x86 preset, the x64 preset and the Vita build, warning-free; the libgxm shim test (`tests/cmake/vita_gxm`) on the desktop; the build's emitter-digest line unchanged.
- [ ] **Step 4:** Identity: `identity.ps1` (T2a.0) on all six routes, both configurations: every hash log and frame digest log equals T2a.0's baseline. Commit.

### Task T2a.2: the NEON shadow compare (M18-D4a item 2)

**Files:**
- Modify: `libs/xd3d8/src/draw_snapshot.cpp` (`same_bytes` becomes `snapshot_bytes_equal`, with a NEON body under `__ARM_NEON` and today's portable loop otherwise), `libs/xd3d8/src/draw_snapshot.h` (declares it for the tests)
- Test: `tests/xd3d8/test_draw_snapshot.cpp`

**Interfaces:**
- `bool xd3d8::detail::snapshot_bytes_equal(const uint8_t* a, const uint8_t* b)` over `kSnapshotBytes` (1,096) bytes, neither pointer aligned. The NEON body loads 16 bytes at a time (`vld1q_u8`), ORs the XORs of a 64-byte block, and exits at the first block that differs; the last 8 bytes (1,096 = 17 × 64 + 8) are compared as one 64-bit word.

- [ ] **Step 1:** Write the failing tests: equal buffers compare equal; a buffer that differs in exactly one byte, at each of the 1,096 offsets and with each of the bit masks 0x01, 0x80 and 0xFF, compares unequal; both buffers misaligned by 1-15 bytes; `DrawStateCache::same_inputs` keeps its behaviour. Run `jsrf_tests.exe -tc="*snapshot*"`; expect a compile failure.
- [ ] **Step 2:** Implement. On ARM the test runs where an ARM host can run it: the ARMv7 build of `tests/xd3d8/test_draw_snapshot.cpp` under qemu-arm in WSL when `arm-linux-gnueabihf-g++` and `qemu-arm` are installed (say so in the commit when they are not), and on the device through a scratch microbenchmark (S15's harness, `C:/Users/jaylo/jsrf-wt/m18-t0b.out/scratch/s15/`, not committed) that also checks `snapshot_bytes_equal` against the portable loop on 1,000,000 random pairs with random single-byte differences and records the µs a draw.
- [ ] **Step 3:** Both presets; the Vita build warning-free; `identity.ps1` on `new_game.txt` and `rokkaku_stage.txt` (the PC runs the portable loop, so this checks the call sites). Commit.

T2a's device check (rules 2 and 4: no regression against base, deterministic identity) runs in T3.8's first device session, so no session is spent on two items whose gains are below E.

### Task S14: skipped

On the user's ruling (spec M18-D1, "T0b's outcome"). G2b is not evaluated, and T2 and T4 are built.

### Task T3.1: thread placement in xplat (M18-D5)

**Files:**
- Create: `libs/xplat/src/vita/thread_placed.cpp` (`sceKernelCreateThread`, `sceKernelStartThread`, `sceKernelWaitThreadEnd`, `sceKernelDeleteThread`, `sceKernelChangeThreadPriority`), `libs/xplat/src/win32/thread_priority.cpp` (`OpenThread` + `SetThreadPriority`), `libs/xplat/src/posix/thread_priority.cpp` (does nothing)
- Modify: `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/sdl/thread.cpp` (desktop placed creation through SDL; join and detach for both kinds of `xplat_thread`), `libs/xplat/src/common/thread_registry.cpp` (placed threads register as `xplat_thread_create`'s do), `libs/xplat/CMakeLists.txt`
- Test: `tests/xplat/test_thread_placement.cpp` (new), `tests/cmake/vita_threads/` (new: the Vita frontend against a shim that records `sceKernelCreateThread`'s priority, CPU mask and stack size and `sceKernelChangeThreadPriority`'s calls, in the style of `tests/cmake/vita_sleep/`)

**Interfaces:**
- `typedef struct xplat_placement { int vita_priority; uint32_t vita_cpu_mask; xplat_priority desktop_level; } xplat_placement;` (`vita_cpu_mask` 0 = every CPU; the SDK's `SCE_KERNEL_CPU_MASK_USER_0` and so on otherwise).
- `xplat_thread* xplat_thread_create_placed(xplat_thread_fn fn, void* arg, size_t stack_size, const char* name, xplat_placement placement)`: on the Vita xplat calls `sceKernelCreateThread` itself, because SDL's Vita thread creation passes priority 0 and mask 0 (`external/SDL/src/thread/vita/SDL_systhread.c:74-82`); desktops create through SDL and set `desktop_level`. The thread registers in the census registry.
- `int xplat_thread_set_priority_of(xplat_thread* thread, xplat_placement placement)`: another thread's priority (the Vita by UID, Windows by `SetThreadPriority`, POSIX nothing); 1 on success. `int xplat_thread_set_own_placement(xplat_placement placement)` sets the calling thread's priority (the Vita's raw priority, a desktop's level; the CPU mask cannot change after creation): the render thread raising itself to 96 (T3.3) and SDL's audio thread, which xplat did not create (T3.4).

- [ ] **Step 1:** Write the failing tests: a placed desktop thread runs, registers under its name and joins with its result; `set_priority_of` on a running placed thread returns 1 on Windows and 1 on POSIX (where it does nothing); the Vita shim test sees priority 96, mask CPU1 and a 512 KiB stack for a placed thread, and a later `sceKernelChangeThreadPriority(uid, 128)`. Run `jsrf_tests.exe -tc="*placement*"` and the shim test; expect failures.
- [ ] **Step 2:** Implement. The Vita `xplat_thread` keeps the UID and the start trampoline's argument; join waits with `sceKernelWaitThreadEnd` and deletes.
- [ ] **Step 3:** Both presets; the Vita build; the shim test configured, built and run on the desktop. Commit.

### Task T3.2: the layout table and xkrnl's roles (M18-D5)

**Files:**
- Create: `libs/xkrnl/include/xkrnl/thread_layout.h`, `libs/xkrnl/src/thread_layout.cpp`, `host_common/thread_layout.h`, `host_common/thread_layout.cpp`
- Modify: `libs/xkrnl/src/ps_thread.cpp` (`host_priority` becomes the policy's placement; the game thread is created with its mask), `libs/xkrnl/src/ke_timer_dpc.cpp` (the DPC thread placed), `libs/xkrnl/src/ke_time.cpp` (the tick thread placed), `libs/xkrnl/CMakeLists.txt`, `host_common/CMakeLists.txt`, `host/boot.cpp`, `host_native/boot.cpp`
- Test: `tests/xkrnl/test_thread_layout.cpp` (new), `tests/xkrnl/test_threads.cpp`, `tests/host_common/test_thread_layout.cpp` (new)

**Interfaces:**
- xkrnl: `enum class HostThreadRole { Game, Guest, Dpc, Tick };` `using PlacementPolicy = xplat_placement (*)(HostThreadRole role, LONG increment);` `void set_placement_policy(PlacementPolicy policy, uint32_t game_start_routine);` set before the guest starts. With no policy, today's `host_priority` levels and no mask. The guest thread whose start routine is `game_start_routine` takes `Game`; every other guest thread `Guest`. The kernel keeps `ThreadContext::base_priority` as today, so `KeQueryBasePriorityThread` is unchanged.
- host_common: `enum class ThreadLayout { Default, M18 };` `enum class ThreadRole { Game, Render, Dpc, Guest, Tick, Audio, Recorder };` `xplat_placement placement_of(ThreadRole, ThreadLayout, int game_cpu, LONG increment);` holding spec M18-D5's table row for row (game 96/80/64/120 on CPU G; render 96 on the other of CPU0 and CPU1, 160 until raised; DPC 112 on CPU2; other guests 129/140/160/180; tick 160; audio 159; recorder 191, all CPUs). `ThreadLayout::Default` gives today's placement for every role. Both boots pass `0x00147FB4` (the game thread's start routine, [profile §5]) and an adapter over `placement_of` to xkrnl.

- As built (T3.2): `host::install_thread_layout(layout, game_cpu, kGameThreadStartRoutine)` in both boots, before `start_services`. Under `default` it gives xkrnl no policy, so the kernel creates its threads exactly as before M18 (at the creator's priority on every CPU, `xplat_thread_create`); `placement_of(..., Default, ...)` describes that placement and is tested, but is not applied. Under `m18` every kernel host thread is created with `xplat_thread_create_placed` and every priority change goes through `xplat_thread_set_own_placement` (`libs/xkrnl/src/host_threads.h`). The role is the start routine's (`role_of_start`), so ThreadContext needs no field.
- [ ] **Step 1:** Write the failing tests: `placement_of` returns every row of the table for both layouts and both `game_cpu` values; a guest thread created with the game start routine is created with the game's mask and priority, another with the common-queue level; LOW guests map to 180 under `M18` and to today's 191 under `Default`; `KeQueryBasePriorityThread` returns the Xbox increment in both layouts; with no policy the levels are today's. Run `jsrf_tests.exe -tc="*layout*,*thread*"`; expect compile failures.
- [ ] **Step 2:** Implement. Both presets. Commit.

### Task T3.3: the Vita render thread (M18-D5)

**Files:**
- Create: `host_native/vita/render_thread.h`, `host_native/vita/render_thread.cpp`
- Modify: `host_native/main.cpp` (on the Vita: parse, create the render thread, join it, exit as today), `host_native/boot.cpp` (under `M18`, the render loop raises its own placement to 96 with `xplat_thread_set_own_placement` at the first frame after `xplat_audio_first_callback_seen` is true), `host_native/CMakeLists.txt`, `host_native/vita/budget.h` (the render thread's 512 KiB stack, `kMainStackBytes`, enters the M15 budget)
- Test: `tests/cmake/vita_threads/` (the frontend creates the render thread at 160 with the render row's mask and stack, and boot runs on it)

**Interfaces:**
- `int host::native_host::run_on_render_thread(const host::Options& options)`: creates the render thread with `xplat_thread_create_placed` and `placement_of(Render, layout, game_cpu, 0)` at 160, runs `boot(options)` on it, and returns its result. `--thread-layout default` creates it at 160 with mask 0, today's main-thread placement. Desktops keep the render loop on the main thread.

- [ ] **Step 1:** Write the failing shim test. Expect a failure.
- [ ] **Step 2:** Implement. The main thread keeps its link-time stack size until T3.8 measures its use with `xplat_stack_committed_bytes`. The Vita build; the shim test. Commit.

### Task T3.4: SDL audio's own priority (M18-D5)

**Files:**
- Modify: `libs/xplat/src/sdl/audio.cpp` (the get-callback T0a.5 registered: on its first call, after registering `SDL audio`, it applies the stored placement with `xplat_thread_set_own_placement` and sets the first-call flag), `libs/xplat/include/xplat/xplat.h` (`xplat_audio_set_role_priority(xplat_audio*, xplat_placement)`, `int xplat_audio_first_callback_seen(const xplat_audio*)`)
- Test: `tests/xplat/test_audio.cpp`

- [ ] **Step 1:** Write the failing tests: the desktop stand-in's callback applies the placement once, on its first call, and the first-call flag is set after it. Expect a failure.
- [ ] **Step 2:** Implement. Both presets; the Vita build. Commit.

### Task T3.5: the options and the thread log (M18-D5, D10)

**Files:**
- Modify: `host_common/cli.{h,cpp}` (`--thread-layout default|m18`, `--game-cpu 0|1`), `host_common/thread_census.{h,cpp}` (`thread <name>: priority <p>, cpus <mask>, queue <individual|common>` at boot and in each census window; queue is individual for priorities 64-127), both boots, `README.md` (the options rows, exit code 2's refusals, the thread line, the render thread on the Vita), `AGENTS.md` (the thread table and its priorities, and that on the Vita the render loop runs on a thread `main` creates)
- Test: `tests/host_common/test_cli_m18.cpp`, `tests/host_common/test_thread_census.cpp`

**Interfaces:**
- CLI: `--thread-layout default|m18` (Vita; exit code 2 on a PC build, `--thread-layout is PS Vita only`); `--game-cpu 0|1` (Vita, with `--thread-layout m18`; exit code 2 otherwise). Both read from `jsrf.cfg` as valued options. Defaults: `default` and CPU0 until T3.8 chooses.

- [ ] **Step 1:** Write the failing tests: the parses and refusals; the thread line's format and its queue word for priorities 64, 127, 128 and 191. Expect failures.
- [ ] **Step 2:** Implement. README and AGENTS in the same commit. Both presets. Commit.

### Task T3.6: the layout's verification on the PC

- [ ] Both presets with `-Xbe`, full `jsrf_tests` and ctest with `JSRF_XBE` (integration tests included; rerun a pacing-only failure on an idle machine before calling it a regression); the Vita production build with the format-5 translation (`stageb.sh`), warning-free; `tests/cmake/vita_threads/` and `tests/cmake/vita_gxm` on the desktop. `integration_native`'s hash compare is unchanged by the layout (the desktop ignores masks).

### Task T3.7: the frozen SELFs for the device session

- [ ] Freeze in `C:/Users/jaylo/jsrf-wt/recorder.out/selfs`: `base` (this workflow's starting commit `4462229e`: main `da091d8` plus O2's tools, the D15.5 ruling and bank format 4; T0b's frozen base SELF was built for the game3 bank before format 4, so it is not reused), `t2a` (T2a.1 and T2a.2), `t3` (T2a plus T3), each with its `jsrf-native` ELF, `param.sfo` and a `FROZEN.txt` of SHA-256 digests. Every SELF uses the format-4 bank `gxm-bank.bin` above (its 40 emitter-digest inputs equal base's, and T2a and T3 change none).

### Task T3.8: the device session (devkit owner)

Take the devkit lock (`C:/Users/jaylo/AppData/Local/Temp/jsrf-devkit.lockdir`, `owner.txt` naming `recorder`); reboot before every run; Console Size; `--renderer gxm --gxm-strict-bank`; `--scene-windows` and `--thread-census` over the route's windows; run folders `C:/Users/jaylo/Desktop/jsrf-razor/JSRF-rec-<arm>-<date>`.

- [x] **Step 1 (σ):** five interleaved base runs of `rokkaku_stage.txt` and five of `fast_route213.txt` with `--catch-up 1`; the fast_route213 runs' `--scene-windows` also hold ten 30-frame windows from frame 1471 to 1770, for Step 4. σ of the run values in free roam (ticks 3600-4400) and gameplay (frames 1681-2941), and each window's sign rule (spec M18-D0 rule 3), go into this plan under "Sign rules" before any paired run of a mechanism.
- [x] **Step 2 (T2a):** five interleaved pairs, base against `t2a`, on each route: pass rule 2 in every window. Deterministic `new_game.txt` on `t2a` with the PC's hash log (pass rule 4).
- [x] **Step 3 (the layout):** `t3` with `--thread-layout default` against `--thread-layout m18 --game-cpu 0` and `--game-cpu 1`, five interleaved triples on `rokkaku_stage.txt`: rules 2 and 5 (the audio thresholds of spec M18-D5, the ADX maximum relative to base); the CPU with the better free-roam median becomes `--game-cpu`'s default.
- [x] **Step 4 (the garage window):** from Step 1's 30-frame windows, the run of windows whose draws, MiB and last file match the PC's 1531-1621 (79.9 draws, 1.08 MiB, `TE001.bin`), checked against the hybrid host's reference with the same windows; the spec's windows table takes the device's frames.
- [x] **Step 5 (checks):** the thread lines match spec M18-D5's table; the render thread's pad, touch and display work as the main thread's did.
- [ ] **Step 6:** a note `docs/superpowers/notes/<date>-m18-t3-device.md` with the numbers (no game data); delete the run folders' `eboot.bin`, ELFs and probes once it is committed; reboot idle in DevKit Size; release the lock (only one whose `owner.txt` names `recorder`).

**As built (2026-10-19, `notes/2026-10-19-m18-t3-device.md`):** one session with T4.6's. Steps 1 and 3 ran as written,
in one interleaved series with `t4` standing for `t3` (T4 at its defaults is T3's inline build plus the thread code,
which inline mode does not run): `m18` passed rules 2 and 5 against the default layout and CPU1 had the better
free-roam median, so both became the Vita's defaults. Step 2 ran as three interleaved rounds of base, `t2a`, `t2` and
`t4` on `fast_route213.txt` only (the bisection of inline mode's gameplay difference, note §5); pass rule 4 on the
Vita is T4.6's deterministic run of the final build instead of `t2a`'s. Step 4 found no device frames that match the
PC's garage signature (left open). Step 5's thread lines match the table; the render thread's live pad and touch
input were not exercised (scripted routes only).

**Sign rules** (filled by T3.8 Step 1, 2026-10-19, five base runs each; `notes/2026-10-19-m18-t3-device.md` §2): free roam
σ = 0.056 fps (E 0.402), rule: five interleaved pairs, every pair favours; gameplay σ = 0.098 fps (E 0.485), rule: five
interleaved pairs, every pair favours.

---

## Phase 2: the recorder (the ruling; eager)

T2 splits xd3d8 into its front and back and runs the back on the game thread (`inline`, `deferred`); T4 adds the
recorder thread. Every T2 sub-task leaves `inline`'s frame lists and hash logs byte-identical to T2a.0's baseline.

### Task T2.1: the layouts header, `xd3d8_back` and its fence (M18-D4.1)

**Files:**
- Create: `libs/xd3d8/back/CMakeLists.txt`, `libs/xd3d8/back/include/xd3d8_back/d3d_layouts.h` (every D3D structure and constant of `xd3d8/d3d_types.h` that needs no guest-memory type), `libs/xd3d8/back/include/xd3d8_back/render_state_ids.h` (the `kRs*` and `kTss*` constants of `render_states.h`), `libs/xd3d8/back/src/include_fence.cpp`, `tests/cmake/xd3d8_back_fence/CMakeLists.txt` and its planted source
- Modify: `libs/xd3d8/include/xd3d8/d3d_types.h` (includes `xd3d8_back/d3d_layouts.h`, keeps `D3DVBLANKCALLBACK` and what needs xmem), `libs/xd3d8/src/render_states.h` (includes `render_state_ids.h`, keeps the shadow accessors), `libs/xd3d8/CMakeLists.txt` (`add_subdirectory(back)`, `xd3d8` links `xd3d8_back` PUBLIC), `tests/CMakeLists.txt`
- Test: the fence's CMake test; every existing xd3d8 test unchanged

**Interfaces:**
- CMake target `xd3d8_back`: C++17, `target_include_directories(xd3d8_back PUBLIC include PRIVATE src)`, links `rhi`, `xshader` and `xplat` only. `include_fence.cpp` holds `#if __has_include(<xmem/guest.h>) || __has_include(<xkrnl/log.h>) || __has_include("shadows.h") || __has_include(<xd3d8/xd3d8.h>)` then `#error "xd3d8_back must not see guest memory, the kernel or the shadows (spec M18-D4.1)"`.
- `tests/cmake/xd3d8_back_fence/`: configures a copy of the back's fence with xmem's include directory added and expects the build to fail; a ctest with `WILL_FAIL` (or a `try_compile` that must fail), run by `ctest -R xd3d8_back_fence`.

- [ ] **Step 1:** Write the fence's CMake test; it fails before the target exists.
- [ ] **Step 2:** Create the target and move the layouts. Both presets; `ctest -R xd3d8_back_fence`; the Vita build. Commit.

### Task T2.2: production in `xd3d8_back`, through `ShadowView`, `BackState` and `BackLog` (M18-D4.1)

The production code moves into the back library and reads its inputs through three interfaces instead of `Device` and
`shadows()`. Nothing is deferred yet: today's `draw_recorder.cpp` calls it synchronously, and the setters keep `BackState`
up to date directly.

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/shadow_view.h` (`ShadowView`), `libs/xd3d8/back/include/xd3d8_back/back_state.h` (`BackState`), `libs/xd3d8/back/include/xd3d8_back/back_log.h` (`BackLog`), `libs/xd3d8/back/include/xd3d8_back/vertex_shader_state.h` (`VertexShaderState`, moved from `shaders.h`)
- Move into `libs/xd3d8/back/src/` (and their headers into `back/include/xd3d8_back/`), reading `ShadowView`, `BackState` and per-draw values instead of `Device`: `draw_state.{h,cpp}` (pipeline, pixel key, combiner config and uniforms, pixel uniforms, sampler), the value half of `draw_snapshot.{h,cpp}` (`DrawStateCache`'s values), `fixed_function.{h,cpp}`, `vertex_path.{h,cpp}` (`fvf_info`, the layouts, `xyzrhw_vertex`; `depth_scale` and `target_size` stay on the front), `vertex_program.{h,cpp}` (the production half), `indexed_vertices.{h,cpp}`, `vertex_workers.{h,cpp}`, `declaration.{h,cpp}`
- Modify: `libs/xd3d8/src/draw_recorder.cpp`, `libs/xd3d8/src/state.cpp` and `shaders.cpp` (each setter also writes `BackState`), `libs/xd3d8/src/state.h` (`StateBlock` loses `vs_constants` and `vs_constant_generation`: only production reads them, `SetVertexShaderConstant` writes them and `write_viewport_constants` rewrites two rows at each vertex-program draw, so they move into `BackState`), `libs/xd3d8/src/device.h` (the device owns a `BackState`), `libs/xd3d8/src/present.cpp` (sets `BackLog` to `xkrnl::warn_once` and `xkrnl::log`), `libs/xd3d8/CMakeLists.txt`, `libs/xd3d8/back/CMakeLists.txt`, `tests/CMakeLists.txt` (the xd3d8 tests also see `libs/xd3d8/back/src`)
- Test: `tests/xd3d8/test_shadow_view.cpp` (new), `tests/xd3d8/test_back_state.cpp` (new); every existing xd3d8 test (`tests/xd3d8/test_shaders.cpp` and `test_vertex_program.cpp` read the constants from the back's state)

**Interfaces:**
- `class ShadowView { explicit ShadowView(const uint8_t* snapshot_bytes); DWORD render_state(DWORD state) const; DWORD stage_state(DWORD stage, DWORD state) const; const uint8_t* bytes() const; }` over the 1,096 bytes from `0x0019DEE0`; a state past 145 or a stage past 3 aborts in test builds.
- `struct BackState { std::array<D3DMATRIX, 10> transforms; D3DMATERIAL8 material; std::map<DWORD, LightSlot> lights; D3DVIEWPORT8 viewport; DWORD multisample_type; rhi::VertexConstantRegisters vs_constants; uint64_t vs_constant_generation; bool write_vs_constants(size_t first, const void* rows, size_t count); }` with `StateBlock::write_vs_constants`'s generation rule (T4.3 gives the map the back's allocator).
- `struct BackLog { void (*warn_once)(void* ctx, const char* function, uint32_t value, const char* message); void (*info)(void* ctx, const char* message); void* ctx; }`; the back's code calls `log.warn_once(...)` where it called `xkrnl::warn_once`. A message built from parts is formatted into a fixed buffer with `std::snprintf`, never a `std::string`.
- Per draw, the production functions take the target's size and the depth scale as values (the front computes them with today's `target_size` and `depth_scale`).

- [ ] **Step 1:** Write the failing tests: `ShadowView` reads the same words as `render_state()` and `stage_state()` over a test shadow block, and refuses a state past the snapshot; `BackState::write_vs_constants` bumps the generation exactly when bytes change, as `StateBlock` does; after a sequence of setters, `BackState` equals the `StateBlock` fields it mirrors, and its constants and generation equal what `StateBlock` held before the move. Expect compile failures.
- [ ] **Step 2:** Move and adapt the code. Every existing xd3d8 test passes unchanged; `ctest -R xd3d8_back_fence` still fails as it must and the real target builds.
- [ ] **Step 3:** Identity: `identity.ps1` on `new_game.txt` and `rokkaku_stage.txt` (both configurations) gives T2a.0's logs. Both presets; the Vita build. Commit.

### Task T2.3: packets and the ring (M18-D4.2)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/packets.h`, `libs/xd3d8/back/include/xd3d8_back/packet_ring.h`, `libs/xd3d8/back/src/packet_ring.cpp`
- Test: `tests/xd3d8/test_packet_ring.cpp` (new: the ring alone, with test bodies; the C++17 standard library only), `tests/xd3d8/test_packets.cpp` (new: every packet type)

**Interfaces:**
- `enum class PacketType : uint16_t { Padding, Snapshot, Draw, Immediate, TextureCreate, TextureUpload, TextureDestroy, OpenFrame, BeginPass, EndPass, Clear, Present, Transform, Material, Light, LightEnable, Viewport, VertexConstants, DeviceParams, ViewportConstants, Retire };` and one body struct per type, in `packets.h` (spec M18-D4.2's list). Every body is trivially copyable except `TextureUploadPacket` (a `std::shared_ptr<const std::vector<uint8_t>>`) and `RetirePacket` (a `std::unique_ptr<VertexShaderState>`), which the consumer moves out and destroys; `static_assert`s list which.
- `struct View { const uint8_t* bytes; uint32_t size; };` a staged view points into its own packet's payload, a direct view at live bytes (spec M18-D4.2).
- `struct PacketHeader { uint16_t type; uint16_t flags; uint32_t bytes; uint64_t sequence; };` in `packet_ring.h`, which knows nothing of the packet types.
- `class PacketRing { explicit PacketRing(size_t capacity_bytes); template <typename Body> Body* begin(uint16_t type, size_t payload_bytes, uint8_t*& payload); void commit(); void publish(); size_t free_bytes() const; bool fits_ever(size_t bytes) const; const PacketHeader* peek(); void release(); uint64_t produced() const; uint64_t consumed() const; }`: capacity a power of two, 8-byte alignment, a padding packet instead of a straddle, `begin` returns null when the packet does not fit now, `fits_ever` is false past half the capacity, `publish` is a release store and `peek` an acquire load. `packet_ring.h`, `packet_ring.cpp` and `test_packet_ring.cpp` use the C++17 standard library only, so the portable check can build them (T4.5).

- [ ] **Step 1:** Write the failing tests: one-thread round trips of test bodies with payloads of 0-200,000 bytes, and of every packet type (`test_packets.cpp`); wrap with padding; `begin` refusing a packet that does not fit and accepting it after `release`; `fits_ever` at half the capacity; an owning packet destroyed exactly once (a counting `shared_ptr` deleter); a two-thread case where a spinning consumer checks 1,000,000 packets' sequence numbers and payload bytes. Expect compile failures.
- [ ] **Step 2:** Implement. Both presets. Commit.

### Task T2.4: the back's context, and setters, frames and textures through packets (M18-D4.1, D4.2)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/back_recorder.h`, `libs/xd3d8/back/src/back_recorder.cpp` (`BackRecorder::execute`), `libs/xd3d8/src/recorder.h`, `libs/xd3d8/src/recorder.cpp` (the front's `Recorder`: builds packets and, in `inline` mode, executes each at once)
- Modify: `libs/xd3d8/src/state.cpp` and `shaders.cpp` (setters send packets instead of writing `BackState`), `libs/xd3d8/src/frame_builder.{h,cpp}` (the front decides when a frame opens and which target a pass draws to, and sends open, pass, clear and present packets; the back acquires, reserves, begins, ends, presents, keeps `last_frame_draw_bytes` and pushes), `libs/xd3d8/src/present.cpp` (Clear and Swap: the front's part), `libs/xd3d8/src/texture_cache.{h,cpp}` (front bookkeeping; `upload_levels` converts into a `std::shared_ptr<const std::vector<uint8_t>>`; creates, uploads and destroys become packets), `libs/xd3d8/src/render_targets.{h,cpp}` (front bookkeeping; its creates and destroys become packets; its log line stays), `libs/xd3d8/src/device.{h,cpp}` (the `Recorder` and the back's context; the `VertexDrawData` pool moves into the back's context), `libs/xd3d8/src/draw_recorder.cpp` (until T2.5 it reads the recording through the back's context)
- Test: `tests/xd3d8/test_frame_builder.cpp`, `tests/xd3d8/test_texture_cache.cpp`, `tests/xd3d8/test_render_targets.cpp`, `tests/xd3d8/test_present.cpp`, `tests/xd3d8/test_state.cpp`, `tests/rhi/test_frame_list.cpp`

**Interfaces:**
- `struct FrameSink { rhi::FrameList (*acquire)(void* ctx); void (*push)(void* ctx, rhi::FrameList&&); void (*finished)(const rhi::FrameList&); void* ctx; };` the back's only door to the FrameQueue and to `Services::frame_finished` (T4.2 wraps `acquire` and `push` in the self-boost).
- `class BackRecorder { BackRecorder(const FrameSink&, const BackLog&, rhi::VertexDrawDataPool&); void execute(const PacketHeader& packet); const BackState& state() const; }`.
- `class Recorder { enum class Mode { Inline, Deferred, Thread }; template <typename Body> Body& packet(size_t payload_bytes, uint8_t*& payload); void send(); }`: in `Inline` mode `packet` builds on a stack-sized scratch of the front and `send` executes at once.

- [ ] **Step 1:** Write the failing tests: the frame packets record today's command sequence (a Swap with nothing recorded presents a frame; a Clear before any draw opens the frame; SetRenderTarget to another surface ends the pass and begins one on the new target; frame numbers); the texture bookkeeping issues today's sequence (a create at CreateTexture, an upload at the first bind and after a Lock, a destroy and create for a texture rebuilt in place, a target for a texture over a render target, magenta for a format it cannot convert, a destroy at Release); a shared-buffer upload records the same frame-record bytes as a copied one; `BackState` after setter packets equals the front's `StateBlock` fields it mirrors. Expect failures.
- [ ] **Step 2:** Implement, `inline` only.
- [ ] **Step 3:** Identity on `new_game.txt` and `rokkaku_stage.txt`, both configurations. Both presets; the Vita build. Commit.

### Task T2.5: draws: the front plans, the back produces (M18-D4.1, D4.2)

**Files:**
- Create: `libs/xd3d8/src/draw_plan.h`, `libs/xd3d8/src/draw_plan.cpp` (the front: today's `prepare`, the range check, the program's refusals, the binds, `FrontSnapshot`), `libs/xd3d8/back/src/draw_production.cpp` (the back: today's `begin_call`, compaction, program vertices, XYZRHW, fixed function, appends, `submit`'s production; `BackRecorder`'s members, declared in `back_recorder.h`, so no header of its own)
- Delete: `libs/xd3d8/src/draw_recorder.{h,cpp}` (split into the two above)
- Modify: `libs/xd3d8/src/draws.cpp` (the entries call the plan), `libs/xd3d8/src/draw_snapshot.{h,cpp}` (`FrontSnapshot`: the bytes, the host inputs, a generation, the pipeline, its unmapped flag and the pixel key), `libs/xd3d8/back/include/xd3d8_back/back_recorder.h` (the back's value cache keyed by the snapshot generation, `SnapshotValues`: the pixel half and each stage's sampler, computed on first use), `libs/xd3d8/src/draw_state.{h,cpp}` (`cached_pixel_half` and `cached_sampler` move to the back; the front keeps `cached_pipeline_state` and `cached_pixel_key`), `libs/xd3d8/CMakeLists.txt`, `libs/xd3d8/back/CMakeLists.txt`
- Test: `tests/xd3d8/test_draw_recording.cpp`, `tests/xd3d8/test_draw_plan.cpp` (new), `tests/xd3d8/test_vertex_program.cpp`, `tests/xd3d8/test_draw_snapshot.cpp`

**Interfaces:**
- `bool plan_draw(Device&, const DrawRequest&)` and `bool plan_immediate(Device&)` (the recorder is the device's): false when the draw is skipped (counted in `DrawStats`, its cause warned once on the front).
- `uint32_t converted_index_count(PrimConversion, uint32_t n)`: the size `converted_indices` would produce, so the front decides an empty draw without generating indices.
- `BackRecorder::run(DrawPacket&)` and `run(ImmediatePacket&)` produce the draw; `run(SnapshotPacket&)` copies the snapshot's bytes into the back always (in `inline` mode too, so both modes read the same bytes) and starts a new generation of `SnapshotValues`. `BackRecorder::counts()` counts snapshots, pixel halves and samplers for the tests.
- A vertex-program draw refused after today's `write_viewport_constants` (no GPU program, a stride past 65,535, an invalid target size) sends a `ViewportConstants` packet (spec M18-D4.1).

- [ ] **Step 1:** Write the failing tests: each skip reason decided on the front leaves the frame as today and counts the same `DrawStats`; a draw opens the frame where today's code first calls `frame()`, a refused vertex-program draw included; the feedback skip keeps its appends; `converted_index_count` equals `converted_indices(...).size()` for every conversion and every n up to 4,096; the vertex-constant generation after a refused vertex-program draw equals today's; a snapshot packet is sent once per change and the back computes its pixel uniforms, combiner uniforms and samplers once per generation; the pixel key warns for the same draws as today; a `VertexShaderState` named by a draw packet is the one `SetVertexShader` selected. Expect failures.
- [ ] **Step 2:** Implement, `inline` only (direct views).
- [ ] **Step 3:** Identity on all six routes, both configurations, jsrf-native plain and jsrf.exe with `--skip-draw-every 2` and `3`. Both presets; the Vita build. Commit.

### Task T2.6: the back's logging and the retire path (M18-D4.1, D4.4)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/back_messages.h`, `libs/xd3d8/back/src/back_messages.cpp` (the once-set and the message ring)
- Modify: `libs/xd3d8/src/shaders.cpp` (`DeleteVertexShader` moves the state out of `g_vertex_states` into a retire packet), `libs/xd3d8/back/src/back_recorder.cpp` (a retire packet: free at once on the front's thread, or post it back through `BackRecorder::set_messages`), `libs/xd3d8/src/recorder.cpp` (the front empties the ring at each Swap and each wait: `warn_once`, `xkrnl::log`, frees)
- Ruling (T2.6): the back posts only from its own thread, so the recorder owns a `BackMessages`, sets it on the back and empties it at each Swap and wait from T4.1 on. In `inline` and `deferred` mode the back runs on the front's thread: it logs through `xkrnl` directly and frees a retired state when its packet runs (`set_messages` unset), so T2.6 adds the class, its tests and the retire path, and no drain point yet.
- Test: `tests/xd3d8/test_back_messages.cpp` (new), `tests/xd3d8/test_shaders.cpp`

**Interfaces:**
- `class BackMessages { BackMessages(size_t once_slots, size_t ring_slots); BackLog log(); void post_retire(std::unique_ptr<VertexShaderState>); template <typename Fn> void drain(Fn&& deliver); uint64_t drops() const; }`: a message is `{kind, function, value, text[160]}`; `once_slots` 1,024 and `ring_slots` 256 (fixed at boot).

- [ ] **Step 1:** Write the failing tests: a repeated (function, value) posts once; messages reach the front's `warn_once` once each, in order; a full ring or once-set drops and counts; a deleted vertex shader stays valid until its retire packet has run, and is freed by the front then. Expect failures.
- [ ] **Step 2:** Implement. Both presets. Commit.

### Task T2.7: `deferred` mode, the waits, the options and the entry check (M18-D4.1, D4.3, D4.5, D10)

**Files:**
- Modify: `libs/xd3d8/src/recorder.{h,cpp}` (copy views into the ring; run the back on the front's thread at a room wait, an oversize packet, the one-frame lag at Swap and teardown), `libs/xd3d8/src/present.cpp` (the lag at Swap; `xd3d8::stop_recorder`), `libs/xd3d8/include/xd3d8/xd3d8.h` (`set_recorder_mode`, `stop_recorder`, `foreign_entries`), `libs/xd3d8/src/device.cpp` (CreateDevice records the front thread's host stack range with `xplat_thread_host_stack_range`; `destroy_device` drains), every entry file under `libs/xd3d8/src/` (the entry check), `libs/xd3d8/src/replacements.cpp` (each row's class), `host_common/cli.{h,cpp}` (`--d3d-recorder inline|deferred`, `--d3d-ring <KiB>`), both boots (set the mode before the guest starts; call `stop_recorder` on the exit path before the render loop's last pop), `README.md`
- Test: `tests/xd3d8/test_recorder_modes.cpp` (new), `tests/xd3d8/test_replacements.cpp` (each of the 92 rows' class), `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- `void xd3d8::set_recorder_mode(RecorderMode mode, size_t ring_bytes)` before the guest starts; `void xd3d8::stop_recorder()` (drains; idempotent); `uint64_t xd3d8::foreign_entries()`.
- CLI: `--d3d-recorder inline|deferred` (`deferred` needs `--deterministic`, exit code 2); `--d3d-ring <KiB>` (a power of two from 64 to 16384, exit code 2 otherwise). `thread` is added by T4.1.
- As built (T2.7): the entry check is `detail::check_front_entry()` (`device.h`), the first statement of every entry but `BlockUntilVerticalBlank` and `d3d__FUN_0018D660`; the rows' classes are `xd3d8::replacement_class(name)` (`RowClass::FrontOnly`, `FrontAndPacket`, `Exempt`). `stop_recorder` drains only on the thread that records (the host's exit path runs on the render thread, where it only logs: in `deferred` mode the last frame's packets are not run). `destroy_device` sends its destroys first and drains after them, before `forget_shaders`. `Recorder::plant_unstaged_snapshots` is the planted packet (snapshot views left on the live shadows). The faults line's pool count already follows the frame-600 rule (the pool's fallbacks after Swap 600); T4.3 adds the scratch's growths and the block's misses. Options: `Options::d3d_recorder_deferred` and `d3d_ring_kib` (0: the platform's default).

- [ ] **Step 1:** Write the failing tests: synthetic call sequences covering every packet type give identical frame lists in `inline` and `deferred`; frame N's packets run during Swap N+1 in `deferred`; a 64 KiB ring in `deferred` runs the back at room waits instead of hanging; a packet larger than half the ring runs inline after an empty-ring wait, with identical frame lists; a planted packet that keeps a pointer into front state the front then changes makes `deferred` differ from `inline`; an entry from a second thread counts one foreign entry; `stop_recorder` drains; the CLI's parses and refusals. Expect failures.
- [ ] **Step 2:** Implement. README: both options, their refusals, the `d3d recorder:` and `d3d recorder faults:` lines in their T2 form (the thread's counts read 0).
- [ ] **Step 3:** Both presets. Commit.

### Task T2.8: T2's verification, and AGENTS

- [ ] **Identity:** `identity.ps1` on all six routes in `inline` and in `deferred`, both configurations, jsrf-native plain and jsrf.exe with `--skip-draw-every 2` and `3`: every hash log and frame digest log equals T2a.0's. Also Linux jsrf-native (GCC and Clang) in `deferred` on the six routes, both configurations, against the same baseline (added after the split's review: the front is found by thread id and the entry check has a range on Linux too).
- [ ] **Suites:** both presets with `-Xbe`, full `jsrf_tests` and ctest with `JSRF_XBE` (`integration_native`, `integration_diff`, `integration_lockstep`); `ctest -R xd3d8_back_fence`; `JSRF_PORTABLE_BUILD=$HOME/.cache/recorder-portable bash scripts/portable_check.sh`; Linux jsrf-native with GCC and Clang (README "jsrf-native"), under `$HOME/jsrf-builds/recorder-linux-gcc` and `recorder-linux-clang`; the Vita production build (`stageb.sh`, `STAGEB_BUILD_DIR=$HOME/jsrf-builds/recorder-stageb`), warning-free; the libgxm shim test.
- [ ] **AGENTS:** the new xd3d8 rule of spec M18-D10 (the split, the ownership table, packets and views, `xd3d8_back` and its fence, immutability, the back's logging, the FrameQueue's lock only while boosted, the back reads no guest memory and writes nothing the game reads); "Workers only read the draw's guest vertex bytes" becomes "the draw's vertex bytes through its view"; `libs/xd3d8/src/vertex_workers.h:34-35` (now under `back/`) to match. Commit.
- [ ] **Device** (in T4.6's first session): `inline` against base, five interleaved pairs on each route: pass rule 2 in every window.

### Task T4.1: the recorder thread and the handshake (M18-D4.5, D4.6)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/handshake.h`, `libs/xd3d8/back/src/handshake.cpp` (the Dekker handshake over atomics and a `Waker` interface; C++17 standard library only), `libs/xd3d8/src/recorder_thread.cpp` (the thread's loop and its xplat semaphores)
- Modify: `libs/xd3d8/src/recorder.{h,cpp}` (`Mode::Thread`: check points, waits through the handshake), `libs/xd3d8/include/xd3d8/xd3d8.h` (`Services::recorder_placement` and `recorder_boosted_placement`: 191 and 128 on the Vita from `placement_of(Recorder, ...)`, LOW and NORMAL on desktops), `host_common/cli.{h,cpp}` (`--d3d-recorder thread`; on the Vita it needs `--thread-layout m18`, exit code 2), both boots (pass the placements; xd3d8 creates the thread with `xplat_thread_create_placed` under the name `d3d recorder` before the guest starts), `README.md`
- Test: `tests/xd3d8/test_handshake.cpp` (new), `tests/xd3d8/test_recorder_modes.cpp`, `tests/host_common/test_cli_m18.cpp`

**Interfaces:**
- `struct Waker { void (*post)(void* ctx); bool (*wait)(void* ctx, uint32_t timeout_us); void* ctx; };` (xplat semaphores in the recorder, `std::condition_variable` in tests).
- `class Handshake { void front_check_point(uint64_t head); void front_wait_until(uint64_t progress); bool back_wait_for(uint64_t head_seen, bool may_spin); void back_published(uint64_t progress); struct Counters { uint64_t check_points, front_waits, front_wait_ns, timeout_wakes, lost_wakes; } counters() const; }` implementing spec M18-D4.6 step for step: check points every draw and Immediate packet, every front wait, every Swap and the 32nd packet; the front never spins; the back spins up to 50 µs only when told it may (`--thread-layout m18`); timed 1 ms sleeps; each waker's skipped-post record; a sleeper counts a lost wake only from a satisfying record.
- Room waits free a quarter of the ring or the packet, whichever is larger (spec M18-D4.2).

- [ ] **Step 1:** Write the failing tests: the stress test of spec M18-D4.6 (random packet sizes, check points, room waits, oversize drains, lag waits; 2 s timeout; no lost wake); a planted waker that reads the sleeper's flag as clear counts a lost wake; a back that sleeps between check points wakes at the next one; `thread` and `inline` give identical frame lists on the synthetic sequences of T2.7; the CLI. Expect failures.
- [ ] **Step 2:** Implement. Both presets. Commit.

### Task T4.2: the priority boost (M18-D4.6)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/priority_boost.h`, `libs/xd3d8/back/src/priority_boost.cpp` (C++17 standard library only)
- Modify: `libs/xd3d8/src/recorder.cpp` and `recorder_thread.cpp` (the front raises around its waits; the back's `FrameSink` raises around `acquire` and `push`; the setter calls `xplat_thread_set_priority_of` with `Services`' two placements)
- Test: `tests/xd3d8/test_priority_boost.cpp` (new)

**Interfaces:**
- `class PriorityBoost { using Setter = void (*)(void* ctx, bool boosted); PriorityBoost(Setter, void* ctx); void raise(); void lower(); uint64_t boosts() const; uint64_t boosted_ns() const; }`: one atomic count; the raiser whose increment found 0 sets 128, the one whose decrement left 0 sets 191; after each call the caller re-reads the count and calls again while the level the count asks for differs from the one it set.

- [ ] **Step 1:** Write the failing tests: two raisers against a fake setter that delays and reorders its calls, over 100,000 interleavings: the level left matches the final count every time; boosts and boosted time are counted. Expect failures.
- [ ] **Step 2:** Implement. Both presets. Commit.

### Task T4.3: the back's memory (M18-D4.6, D4.7)

**Files:**
- Create: `libs/xd3d8/back/include/xd3d8_back/back_memory.h`, `libs/xd3d8/back/src/back_memory.cpp` (the back-private block, a counting `std::pmr::unsynchronized_pool_resource` over it, and the scratch growth counters)
- Modify: `libs/xd3d8/back/include/xd3d8_back/back_state.h` (the light map takes the back's allocator), `libs/xd3d8/back/src/draw_production.cpp` (clip vertices, converted indices and the compaction's vectors are members of the back's context and count their growth), `libs/xd3d8/back/src/back_recorder.cpp` (the counters by kind, and the frame-600 rule), `host_native/vita/budget.h` (the block, the scratch peak, the ring, the message ring and the recorder's 256 KiB stack in the ledger and M17-D15.2's headroom check)
- Test: `tests/xd3d8/test_back_memory.cpp` (new)

**Interfaces:**
- `struct BackAllocations { uint64_t pool_fallbacks, scratch_growths, block_misses, after_frame_600; };` read by the `d3d recorder faults:` line; the block is sized from the T2 build's peak use on the PC (`back block peak` in the `d3d recorder` line) × 1.5.

- [ ] **Step 1:** Write the failing tests: a steady synthetic sequence of 1,000 frames makes no back allocation after its first frames; growing past the scratch's peak counts one growth; a block miss and a pool fallback are counted by kind; the frame-600 count counts only what comes after frame 600. Expect failures.
- [ ] **Step 2:** Implement. Both presets; the Vita build. Commit.

### Task T4.4: the recorder's log lines (M18-D10)

**Files:**
- Modify: `libs/xd3d8/src/present.cpp` (every 600 frames and at exit: `d3d recorder:` and `d3d recorder faults:`, formatted on the front from the counters of T2.7 and T4.1-T4.3), `README.md` ("What a run shows": both lines and the census's `d3d recorder` row; the census's `game acquire` waits are the producer's, the recorder's in `thread` mode), `host_common/thread_census.cpp` (nothing to change if the registry names the thread; checked by a test)
- Test: `tests/xd3d8/test_present.cpp`, `tests/host_common/test_thread_census.cpp`

- [ ] **Step 1:** Write the failing tests: both lines' formats in each mode. Expect failures.
- [ ] **Step 2:** Implement. README. Both presets. Commit.

### Task T4.5: T4's verification on the PC

- [ ] **Identity:** `identity.ps1` on all six routes in `thread`, both configurations, jsrf-native plain and jsrf.exe with `--skip-draw-every 2` and `3`: every log equals T2a.0's. Also Linux jsrf-native in `deferred` and `thread` on the six routes, both configurations.
- [ ] **`integration_native` in `thread`:** a `TEST_CASE` in `tests/integration/test_native.cpp` runs `new_game.txt` with `--d3d-recorder thread` against the hybrid host's `--recompiled all` run.
- [ ] **Portable:** `scripts/portable_check.sh` also builds `packet_ring.cpp`, `handshake.cpp` and `priority_boost.cpp` with `tests/xd3d8/test_packet_ring.cpp`, `test_handshake.cpp` and `test_priority_boost.cpp` (the C++17 standard library only) with GCC and Clang, runs them, and compiles them for ARMv7 and AArch64; under qemu-arm the ARMv7 build runs where `qemu-arm` is installed.
- [ ] **Suites:** as T2.8's, and the Vita production build. Commit what the checks needed.

### Task T4.6: the device sessions (devkit owner)

Freeze `t2` (T2's head, `inline`) and `t4` (T4's head) SELFs in `C:/Users/jaylo/jsrf-wt/recorder.out/selfs`, with the format-4 bank. Every run as in T3.8; `--thread-layout m18 --game-cpu <T3.8's choice>` in both arms of each comparison.

- [ ] **Step 1 (T2):** `inline` (`t2`) against base, five interleaved pairs on each route: pass rule 2 in every window.
- [ ] **Step 2 (the recorder):** `--d3d-recorder thread` (`t4`) against `inline` (`t4`), interleaved, as many pairs as T3.8's sign rule for free roam asks, on `rokkaku_stage.txt`; and five pairs on `fast_route213.txt`. Pass rule 3 in garage free roam (ticks 3600-4400); rule 2 in every window; gameplay, garage skating and heavy reported.
- [ ] **Step 3 (the ring):** `--d3d-ring 256`, `512` and `1024` in `thread`, five interleaved triples on `rokkaku_stage.txt`: the size with the best free-roam median, unless its `waits: room` and `oversize` counts say otherwise, becomes the Vita's default (spec M18-D10).
- [ ] **Step 4 (safety):** a normal-mode run of every route with the default: the `d3d recorder faults:` line at 0, the audio thresholds (spec M18-D5); a deterministic `new_game.txt` with the PC's hash log in `thread`.
- [ ] **Step 5 (for T5 and T6):** one Razor-sampled run of `t4` in `thread` (the `sampling` build recipe of T0b, scopes off) covering heavy, gameplay and free roam, with heavy's update and draw ranked separately (the user's direction of 2026-10-18, 14:50).
- [ ] **Step 6:** when Step 2 passes, `thread` becomes the Vita's default with a GPU-vertex renderer and `--thread-layout m18` (`host_common/cli.cpp`, README, spec M18-D10's table); a note `docs/superpowers/notes/<date>-m18-t4-device.md` with the numbers; the run folders' `eboot.bin`, ELFs and probes deleted once it is committed; reboot idle in DevKit Size; release the lock.

### Task T4.7: the front's cost (M18-D4.10)

After T4.6's first series (s3) `thread` gained only about 3% over `inline`: the game thread kept 86-91% of the
recording cost. Spec M18-D4.10 says where the front's time went and what changed. As built (commits on
`claude/wt-front-cost`, 2026-10-19):

**Files:**
- Modify: `libs/xd3d8/back/include/xd3d8_back/packet_ring.h`, `libs/xd3d8/back/src/packet_ring.cpp`, `handshake.h`, `handshake.cpp` (each side's fields on cache lines of their own; the private copies of the other side's position; `Handshake::Config::wake_bytes`, `front_check_point(head, force)`, `Counters::posts` and `held_posts`), `libs/xd3d8/src/recorder.{h,cpp}` (only Present's check point forced; the oversize bytes; the `d3d recorder wakes:` line), `recorder_thread.cpp` (wake_bytes: a quarter of the ring, at most 64 KiB), `present.cpp` and `xd3d8.h` (`xd3d8::log_recorder_lines()`), `host_common/run_measurements.cpp` (the recorder's lines at every census window's edge; `--d3d-copy`)
- Create: `libs/xd3d8/back/include/xd3d8_back/capture_copy.h`, `libs/xd3d8/back/src/capture_copy.cpp` (`prefetching_copy<Blocks>`, NEON blocks with PLD on ARMv7; in `xd3d8_back` and the portable build's `xd3d8_sync`), `libs/xd3d8/back/include/xd3d8_back/index_range.h` (`index_range_blocks<Lanes>`, NEON lanes with PLD on ARMv7)
- Modify: `libs/xd3d8/back/include/xd3d8_back/packets.h` (`stage_packet(ring, packet, CaptureCopy)`), `host_common/cli.{h,cpp}` (`--d3d-copy prefetch|plain`), `libs/xd3d8/src/device.{h,cpp}` (`set_capture_copy`; `AllocationSizes`), `draws.cpp` (the remembered allocation sizes), `draw_plan.cpp` (the index scan), `shaders.cpp` (the remembered vertex shader), `libs/xkrnl/src/arena.{h,cpp}`, `mm.cpp`, `libs/xkrnl/include/xkrnl/kernel.h` (`arena_block_generation()`), `README.md`
- Test: `tests/xd3d8/test_handshake.cpp` (batched wakes: held below the threshold, posted at it, forced always, a held post runs by the timeout with no lost wake; the stress test with batched check points), `test_capture_copy.cpp`, `test_index_range.cpp` (new, portable), `test_recorder_modes.cpp` (both copies give inline's frame lists), `test_present.cpp` (the wakes line), `test_shaders.cpp`, `test_draw_recording.cpp` (a buffer made again at a freed one's address is bounded by its own size), `tests/xkrnl/test_memory.cpp` (the block generation), `tests/host_common/test_cli_m18.cpp`

- [x] **Step 1:** the failing tests, then the changes, one commit each (cache lines and batched wakes; the capture copy; the index scan; the remembered vertex shader; the remembered allocation sizes).
- [x] **Step 2 (PC):** identity of hash and frame-digest logs across `inline`, `deferred` and `thread` and against the T4 build's `inline` on fast_route213, garage_free_roam and dogenzaka_stage, both recording configurations, jsrf-native and jsrf.exe `--skip-draw-every 2`; heavy's game thread in `thread` mode before and after (spec M18-D4.10's table).
- [ ] **Step 3 (device):** the T4 build (`claude/wt-recorder` at `da626e79`) against this one, `thread` mode, interleaved pairs on fast_route213 and `rokkaku_stage.txt` as T4.6 Step 2; and `--d3d-copy plain` against `prefetch` on this build, to keep or drop the NEON copy. The census windows now carry the recorder's lines at their edges.

---

## Phase 3: runtime, ports and compilation (to be detailed when reached)

### Task T5: runtime costs past G3 (M18-D7)

- Run e's counts on the T4 build first (the counts build of T0b, rebased on T4). Then emulated TLS through TPIDRURW (after the ELF scan), host crossings and specialized entries, barriers; each item only past G3 (0.3 ms a tick in a goal window), A-B each.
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
  line `native billboard group: 0x000C3A60, 0x000C2FE0, 0x000C29C0 with six selected typed helpers`),
  `host_native/runtime/typed_game_row.h` (the bridge over a register view), `host_native/CMakeLists.txt`,
  `tests/CMakeLists.txt`, `tests/native/test_typed_game_row.cpp`, README (the boot's lines), AGENTS.md (the native
  hot-path rule).
- Helpers: typed `matrix::push`, `pop`, `translate_by`, `rotate_y`, `transform_point`, `math::absolute`; the children's
  methods, the renderer's +0x128 and +0x9C and the model's +0x14 through `call_indirect_at_site` (T5.3), the target
  read before the return address is pushed, as the generated macro does; `0x000C29C0` called from `0x000C2FE0` through its slot, read at each call (the
  native body when this install owns it).
- [x] Step 1: failing tests with a fake policy: the three passes' filters (`+0x30 & 2`, `+0x4C == 2`, the depth test
  against `0x001CCA24`), the render-state calls' arguments and order, the per-child stack effects; the install's skips
  (a helper row not selected, a slot owned by another override, a write hook) and its RET checks (4, 0, 4).
  [x] Step 2: implement. [x] Step 3: tests, `integration_native`, the Vita build. [x] Step 4: commit.
  [ ] Step 5 (device): the stage; heavy beside it.
- Done as (ruling): the three bodies are installed each in its own slot, all three or none (a write observer, an
  unselected helper or another owner of any of the three keeps every translation). `0x000C3A60` compares each child's
  +0x30 target with `0x000C2FE0` and on a match calls that entry's slot, read at each call: what `call_indirect` runs
  for it, without the lookup; a slot that still holds this install's body runs it inline. The registers live in
  locals and reach the Cpu only around guest-visible calls and the returns, and the helpers' typed bridges run on the
  locals (`run_unobserved_typed_game_row_on`; spec M18-D8, T6.2 amendment): the first two forms, on the Cpu's fields
  and with the Cpu synced around every helper, were 9% and 18% slower than the translation on the PC. The private
  comparison with the translation (30,000 random worlds, GCC and Clang) and the measurements are in the T6 profile
  note's section 12: the group's own time is 25.8% below the translation's in the stage and 22.5% in heavy on the PC
  (21.1 and 12.9 us a tick); the device estimate is about 0.75 ms a tick in the stage and 0.4 in heavy (ranges
  0.6-0.9 and 0.3-0.5), G5 0.34 and 0.22. With push and pop A/B'd together at every call the debug build trips the
  token watchdog in the title flyover, so they ran one row a run on `fast_route213.txt` and at every 16th call over
  `dogenzaka_stage.txt`.

#### Task T6.5: the task-tree traversals (native hot path; target window: the stage)

Corrected 2026-10-19 (the T6 review; `notes/2026-10-19-m18-task-walks.md` section 1 has the whole reading):

- `0x000110A0` (372 B, thiscall, RET 0x1C), the draw walk, walks a run list (+0x34) and does not recurse. Per task
  that passes three flag tests: push, the +0xC draw method, pop; with argument bits 0x1110 it also keys each drawn task
  (+0x14 from the float at +0x10: x87 compare against 0.0f), appends it to the manager's sort list (`0x000129D0`
  empties it, `0x00012A00` appends) and, after the walk, sorts it (`0x000131A0`) and draws it again in key order from
  its head (`0x000129F0`, next at +0x40): the sorted second pass. Tasks with argument [6]'s flags get a second draw
  moved by `translate_by` of their +0x18. 17 calls a tick in every window; the stage visits 12,416 tasks a tick and
  draws 1,359 (`0x000110A0` alone is 1.76 ms of translated time there).
- `0x00011070` (47 B, the update walk) and `0x00011D00` (157 B, the late update walk) are the two that recurse (once a
  tick each, 746 tasks in the stage): `load_identity` and the +0x4, or +0x8, method per live task; `0x00011D00` also
  deletes killed tasks and their children (`0x00011B90`, which calls the deleting destructor, and the destructor at
  vtable +0), reading the next sibling first. `0x00011B90` is a translated helper, called through its slot.

Share: 4.77 stage, 0.97 heavy, 0.29 gameplay, 0.38 free roam; removed (estimate) 2.35, 0.50, 0.15, 0.19; G5 0.48 in
the stage. Re-estimated after the port (below): 0.06-0.14 ms in the stage, 0.01-0.03 in heavy.

- Created: `game/src/task/sort_list.cpp` (the four small helpers, decompiled first: `tools/decomp_frontier.py` closes
  them), `tests/game/test_task_sort_list.cpp`, `host_native/runtime/task_walk.h`, `task_walk_install.{h,cpp}`,
  `tests/native/test_task_walk.cpp`, `tests/native/test_task_walk_install.cpp`,
  `docs/superpowers/notes/2026-10-19-m18-task-walks.md`. Modified: `game/overrides/task.inc` (four rows),
  `game/src/task/task.h` and README, `game/hybrid/src/footprints_support.{h,cpp}` (`sort_node_appended`), the counts
  (328 -> 332), `host_native/boot.cpp` (three install lines), `host_native/CMakeLists.txt`, `game/CMakeLists.txt`,
  `tests/CMakeLists.txt`, README (the boot's lines).
- [x] Step 1: failing tests: the sort list's rows (clear from the global manager, append in the original's order, the
  sort, the head; footprints); the bodies over hand-built lists and trees with a fake policy (the three tests, the skip
  and moved draws, the keys of 1.0, 2.0, -1.0, NaN, -0.0 and a denormal with FNSTSW's word in EAX, the sorted second
  pass, `translate_by(+0x18)`, a draw that relinks the run list, depth-first update order, killed tasks skipped, both
  deletion paths of `0x00011D00` with the saved next sibling, recursion through the slots, every register and saved
  dword at the return); install skips (rows not selected, another owner, a write observer), RET checks (0x1C, 0, 0, 4
  at `0x00011B90`) and the installed bodies against the generic bridges. [x] Step 2: implement (each walk installs on
  its own). [x] Step 3: tests on both presets; every-call A/B of the four rows on four routes (`sort_descending` on
  the stage hits an A/B harness fault, note section 3, and the stage's scrubbed hash compare covers it);
  `integration_native`, `fast_route213.txt` and `save_game.txt` against the hybrid host; `integration_recomp`,
  `integration_diff`; the portable check; Linux GCC and Clang; the Vita build. [x] Step 4: commit.
- Measured on the PC (note section 4): the native draw walk spends 2.7-5.6% less own time a call than its translation,
  the update walk 0.4-4.2% less, the late update walk the same in the stage and 3.8-9.5% more elsewhere (about 1 us a
  tick): 9 us a tick less in the stage. The draw walk's time is its run list's memory latency, which no exact port
  shortens.
- [ ] Step 5 (device): the stage; heavy beside it. Expected (estimate) 0.06-0.14 ms a tick in the stage, below pass
  rule 3's E (0.64 ms there): A-B it in one arm with T6.2, and keep or revert both by that arm.

#### Waiting candidates

T6.6 (the keyframe update `0x000B45A0`, `0x000B46E0`: 0.63 ms share in the stage) and T6.7 (the mesh draw glue
`0x00159650`, `0x00155F40`, `0x00155FE0`: 1.17 in heavy, 0.38 in the stage) are below G4 in every goal window. They
are re-ranked after T6.1-T6.5 land, from a new run-d capture of each window (the run-d harness with T6.0's sync).

### Task T7: profile-guided compilation (M18-D6)

- S16 probe first; `JSRF_VITA_PGO=generate|use`, `JSRF_VITA_PGO_DIR`, `JSRF_VITA_PGO_OPT=os|o2`, `JSRF_VITA_LTO`; training on deterministic and normal-mode runs merged with `arm-vita-eabi-gcov-tool`; `tests/cmake/vita_pgo/`. The device hash log against the PC's; A-B per arm.

## Phase 4: acceptance

### Task T8: M18-D0 on the final build

- D0's runs on the final build; README, AGENTS (D10's changes), the spec's status; the full suite on both presets, the portable check, the Linux and Vita builds; the whole-branch `sdd-reviewer` review.
