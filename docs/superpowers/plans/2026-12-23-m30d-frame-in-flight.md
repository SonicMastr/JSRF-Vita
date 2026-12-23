# M30d: the device thread, phase 2, second part: the frame in flight (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In thread mode the device thread plays frame N, Jet2's `Present` included, while the game thread updates
and records frame N+1, with exactly the same frames drawn.

**Architecture:** Jet2's `Present` gets a parameter that says which of its two parts run; anchored edits bracket
its statements. `Swap` becomes a split entry: it records `PresentFrame`, runs the game part, records the two flags
the next frame's draws read, and waits only until the frame before has been played. Three values the two parts
share (the menu and stage flags, the frame count, the tick count) get a copy on each side.

**Tech stack:** C++17 (portable core; PC tests with doctest in WSL, GCC and ThreadSanitizer), C++20 for the Vita
units (clang), Python 3 for the build (`jet2/port/build`, `jet2/port/calls/*.py`).

**Spec:** `docs/superpowers/specs/2026-12-23-m30-device-thread-design.md`, section 12 (D18 to D23). Read sections
11 and 12 first, and D1 to D12 for what exists. This plan does not repeat the reasons.

## Global constraints

- **Nothing of Jet2 is copied into this repository.** Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`,
  `/mnt/c/Users/jaylo/jsrf-ref/Jet2` in WSL, HEAD 837fa76) has no licence file. We hold only our own new files, build
  scripts that compile the user's clone, and anchored text edits (a short anchor of Jet2's text plus our inserted
  text). Never modify the clone. Never write a copy of a Jet2 file inside the repository, also not under an ignored
  folder; a test that needs a patched copy writes it under `$HOME/.cache` or `/tmp` and deletes it.
- **No statement of `Present` moves and none is rewritten.** The edits insert conditions and braces around Jet2's
  own statements, and replace a name where D19 gives a value two copies. An anchor is a short piece of Jet2's text;
  where a bracket must open or close between two statements, anchor on the statement that follows.
- **No game data, generated sources or build output are committed.**
- **Exactness.** `inline` mode hands the renderer exactly the frames it does today, and `thread` the frames
  `inline` does. A record carries bytes, never a recomputed value. The fakes of the tests are our own model of
  what Jet2's functions do, written from reading them, not copies.
- Human-readable code: descriptive names, small functions, one responsibility a file, a short comment on anything
  that is not obvious, with the spec's decision (`spec M30-D20`).
- Warning-free with `-Wall -Wextra -Werror` (tests) and the port's flags.
- **Test first**: write the failing test, see it fail, implement, see it pass.
- One commit a task, on your worktree's branch, never pushed. End each message with
  `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git add -A`; add files by name. Pass
  `-c diff.ignoreSubmodules=all` to git. Never `git stash`. LF line endings.
- **Do not run the whole port build** (`scripts/jet2_port_build.sh`): other work shares WSL. Compile checks of single
  files and the test scripts are fine (at most 8 jobs). No devkit, no `psp2ctrl`, no `psp2run`. Install and download
  nothing. No subagents. No advisor.
- Vita kernel or libgxm facts come from `C:\Users\jaylo\.claude\skills\vita-sdk-reference\references\`
  (`System_Internals_Guide.md`, `Graphics_Internals_Guide.md`): grep it and cite the line; do not answer from memory.

## Facts

### Jet2's `Present` (`host/device.cpp` at 837fa76, line 1519; read it there, and read the copy the build patches)

Its statements, in order, and the part each belongs to (spec D18). "Port" marks a line one of our earlier edit
lists inserts (`jet2/port/build/edits.py`), which this plan's edits meet in the patched text:

| # | Statements | Part |
|---|---|---|
| 1 | `jet2_phase_present_begin()` (port) | both reach it; the hook ignores a call off the game thread (Task 4) |
| 2 | `s_lastPresent = GetTickCount();`, the declarations of `next` and `now` | both |
| 3 | `if (next < now - 0.1) next = now;` | game |
| 4 | `NextScene();` to the end of the `JSRF_TEST_SLOWDRAW` block (the back target, the screenshot family, the copy to the front surface that the port compiles out, `g_gpu->EndFrame`, `ShowAtRenderScale`) | device |
| 5 | `if (!s_fast || s_fastTimes > 1) WaitUntil(next);` | game |
| 6 | `g_gpu->Present();`, `jet2_phase_present_end()` and `jet2_gxm_log_stats()` (port), `s_hdrShowing = -1;` | device |
| 7 | `next += ...;` | game |
| 8 | `s_swapCount = s_swapCount + 1;` | device: `s_swapCount`; game: its own count (D19) |
| 9 | the `if (s_fast) { ... }` block (the vblank count and the game's callback) | game, with the game's count in the callback's data |
| 10 | `HostTextureFrame(); HostWatchFrame(); jet2::device::frame_end();` (port) `GeometryFrame();` | device |
| 11 | `HostSkipToMission();` to `ApplyDisplaySettings();` (the flags, the ticks, `TestFrame`, the input log, where, Discord, sync, the frame record, the event pump, the settings) | game; the two flags go to the game's copies, and to the device's as well when both parts run (D19) |
| 12 | from the comment `// a frame that took longer than two refreshes` to the function's end (the hitch line, `WindowTitle`, the slow-frame line, the statistics and the line every two seconds) | device |

`D3DDevice_Swap(flags)` (line 1917) is `if (flags != 2) Present();`.

Other places the values of D19 are read or written (patched file; find each by its text):

- `s_menu` on the game thread: `TestFrame` (`if (s_playStart < 0 && !s_menu)`), `HostHudAway`, and
  `jet2game_bar` (ours, plan M30c). Every other reader draws: the device's.
- `s_swapCount` on the game side: `HostFrameNumber`, and the two `XVBlankData data = { s_vblankCount, s_swapCount,
  0 };` (the vblank thread's and statement 9's). Every other reader (the reports, `DumpingThisFrame`, `DumpDraw`,
  the `JSRF_SKIP` test) is the device's.
- `s_ticks`: `HostSkipDraw`, `ApplyTickRate`, statement 11, `HostTicks`, `HostGameSeconds`: the game's. The frame
  digest reads `HostTicks()` through a function our `jet2/port/host/renderer.cpp` gives it.
- `s_display.pending` (set by `HostRemakeTargets` and `HostApplyDisplaySettings`, both direct entries), read by
  `ApplyDisplaySettings`; `s_newTickRate` (set by `HostSetTickRate`, a direct entry), read by `ApplyTickRate`.

### What exists after plan M30c (read the code as merged; where a name here differs from the code, the code wins)

The kind `split` in `calls/entries.py` (a hand-written entry with a waiting index and no trampoline);
`calls/entry_points_resources.cpp`; the game thread's copies of the bound targets; `jet2game_bar`;
`jet2_calls_enter_waiting(index)`; `DeviceThread` with `write`, `wait_until_played`, `reserve`, `commit`;
`gxm::Ring::end_frame()` (wakes the consumer and waits until it has passed the position of the `end_frame()`
before); the calls line with its parts; check mode's list of reads (`calls/read_check.*`).

## The tasks (one worktree, in order)

### Task 1: the edits of `Present` and the copies

**Files:** `calls/calls_patches.py`, `calls/entries.py`, `calls/device_layer.h`, `calls/device_side.h`; tests
`tests/calls/test_patched_calls.py`, `test_entries.py`, `test_build_step.py`.

**Interfaces produced:**

- `calls/device_side.h`: `enum { JET2_PRESENT_DEVICE = 1, JET2_PRESENT_GAME = 2, JET2_PRESENT_BOTH = 3 };` and
  `void jet2_calls_wait_played(void);` (returns at once when nothing is unplayed or the caller is not the game
  thread in thread mode).
- Edits of `device.cpp` (each anchor as often as its entry says; `check_patches.py` verifies them):
  1. `static void Present() {` becomes `static void Present(int jet2_parts = JET2_PRESENT_BOTH) {` (and the same
     for a forward declaration if the file has one).
  2. The brackets of the table above: statements 3, 5 and 7 each behind `if (jet2_parts & JET2_PRESENT_GAME)`;
     statements 4, 6, 10 and 12 each inside `if (jet2_parts & JET2_PRESENT_DEVICE) { ... }`; statement 9's
     condition gets `(jet2_parts & JET2_PRESENT_GAME) && `; statement 11 inside
     `if (jet2_parts & JET2_PRESENT_GAME) { ... }`. A declaration that a later part uses must stay outside the
     brackets; if one is inside (check `back`, `slow`, `view`, `lastFrame`, `lastPresent`, `took`), say so in the
     report and keep the build's meaning with the smallest bracket that compiles.
  3. Statement 8 becomes: the device part counts `s_swapCount`, the game part counts `jet2game_swapCount`.
  4. Two new statics near `s_menu`: `jet2game_menu`, `jet2game_stage`, and one near `s_swapCount`:
     `jet2game_swapCount` (volatile, as `s_swapCount` is). In statement 11 the two flags are computed once and
     stored in the game's copies, and in `s_menu` and `s_stage` too when the device part also runs.
  5. The game-side readers: `TestFrame`'s and `HostHudAway`'s `s_menu` become `jet2game_menu`;
     `HostFrameNumber`'s and both `XVBlankData`'s `s_swapCount` become `jet2game_swapCount`; `jet2game_bar`
     (in this list's own inserted text) reads `jet2game_menu`.
  6. Before `ApplyDisplaySettings();` in statement 11: `if (s_display.pending) jet2_calls_wait_played();`
  7. After the end of `Present`, inside an `extern "C"` block:
     `void jet2dev_present(int parts) { Present(parts); }`,
     `void jet2dev_frame_flags(int menu, int stage) { s_menu = menu != 0; s_stage = stage != 0; }`,
     `void jet2game_frame_flags(int * menu, int * stage)` (answers the game's copies),
     `int jet2game_tick_rate_pending(void) { return s_newTickRate != 0; }`,
     each with a comment: who calls it, on which thread, the spec decision.
- `entries.py`: `D3DDevice_Swap` and `HostSkipDraw` become `split`; `ADDED_BY_EDITS` gains the four functions of
  edit 7.

- [ ] Write the failing Python tests: the two kinds; each edit applies as often as it says to a patched copy under
      `$HOME/.cache`; in the patched text of `Present` every statement of the table is still present exactly once
      and in the same order (compare the sequence of a fixed list of short marker strings, one a statement, before
      and after the edits); the game-side readers name the game's copies and the device-side ones (`DumpDraw`,
      `ReportFrameEnd`, `PlaceQuick`) still name `s_swapCount` and `s_menu`.
- [ ] See them fail; implement; `bash jet2/port/tests/calls/run_py.sh` passes. Compile the patched `device.cpp`
      alone for the Vita the way the suite's compile check does, if the suite has such a step for it; if not, say
      in the report that only the whole build compiles it.
- [ ] Commit: `jet2 calls: Present in two parts by anchored edits, and a copy of three values on each side`.

### Task 2: `Swap` and `HostSkipDraw` as split entries

**Files:** `calls/records.h`, `replay.cpp`, `engine.cpp`, `engine.h`, `device_thread.*`, `option.*`,
`entry_points_resources.cpp` (or a new `calls/entry_points_frame.cpp` for these two entries),
`sizes_check.cpp`; tests `tests/calls/fake_device_layer.*`, a new `tests/calls/test_flight.cpp`, `test_inline.cpp`,
`test_option.cpp`, `run.sh`.

**Interfaces produced** (spec D18 to D21):

- Records: `PresentFrame { header; }` (replay: `jet2dev_present(JET2_PRESENT_DEVICE)`),
  `FrameFlags { header; uint8_t menu, stage; uint16_t unused; }` (replay: `jet2dev_frame_flags`),
  `Ticks { header; uint32_t ticks; }` (replay: stores the device thread's copy).
- `DeviceThread::end_frame()` forwards to the ring's; its waits and their time are counted (`frame_waits`,
  `frame_wait_us`).
- Flight is on in thread mode unless `JET2_FRAME_IN_FLIGHT=0`, or one of `JSRF_SHOT`, `JSRF_CAPTURE`, `JSRF_BURST`,
  `JSRF_REPORT` is set; decided once in `start()`, with one log line when thread mode runs without it
  (`calls: frames are not in flight: <why>`). The ring's default is 512 KB.
- `D3DDevice_Swap(flags)`:
  - off the game thread, in `inline` or `check` mode, or without flight: today's waiting path and Jet2's function
    (check mode: Task 3);
  - `flags == 2`: nothing (Jet2 presents only when the flags are not 2);
  - else: `sync_point()`; write `PresentFrame`; `jet2dev_present(JET2_PRESENT_GAME)` (its first line is the
    phase's begin mark, statement 1); write `FrameFlags` from `jet2game_frame_flags`; `jet2::calls::frame_end()`;
    `end_frame()`; `jet2_phase_present_end()` (the game part never reaches statement 6's).
- `sync_point()` also writes `Ticks` when `HostTicks()` differs from the count last written (thread mode only).
- `unsigned long jet2_calls_ticks(void)` (`calls/device_side.h`): the device thread's copy when the caller is not
  the game thread and thread mode runs, else `HostTicks()`.
- `HostSkipDraw()`: off the game thread or not in thread mode: Jet2's function behind today's waiting path, except
  that check mode does not look at its reads there (thread mode no longer waits). Thread mode: when
  `jet2game_tick_rate_pending()`, wait until all records are played (counted as a wait of `HostSkipDraw`); then
  Jet2's function on the game thread.
- `jet2_calls_wait_played()`.
- The calls line gains `frame wait 0.00 ms` after the waits' part (a frame's mean time in `end_frame()`).

Before writing `HostSkipDraw`'s half, read Jet2's function and everything it calls in `device.cpp` and list in the
report every static of that file its call tree reads or writes, with which thread owns it after this plan. If one
is the device thread's, stop that task and report it (the entry then stays waiting).

The fake device layer gets `jet2dev_present(parts)` (it records the calling thread and the parts, the device part
sets the fake's frame count, the game part sets the fake's game copies from values the test gives and can call
`jet2_calls_wait_played()` when the test's "settings pending" is set), `jet2dev_frame_flags`,
`jet2game_frame_flags`, `jet2game_tick_rate_pending`, and at every fake draw it records the fake's device flags and
`jet2_calls_ticks()`.

- [ ] Write the failing tests (`test_flight.cpp`, real second thread, also under ThreadSanitizer):
      (1) with the fake's draw held by a latch, `Swap` returns while the frame's draws are unplayed, and the game
      part ran on the game thread before the device part ran on the device thread;
      (2) a second `Swap` does not return until the first frame's device part has ended (hold the fake's device
      part with a latch; the second `Swap` returns only after the release);
      (3) the next frame's first draw sees the flags the game part of the frame before computed, although the test
      changed its game values again right after `Swap`;
      (4) every draw sees the tick count the game thread had when it recorded the draw, although the test raises
      the count right after `Swap`; the count crosses once a change, not once a draw;
      (5) `flags == 2` records nothing and calls nothing;
      (6) `JET2_FRAME_IN_FLIGHT=0`, and each of the four test switches: `Swap` waits and the fake gets
      `jet2dev_D3DDevice_Swap` on the game thread; the log line names the reason;
      (7) `HostSkipDraw` does not wait while records are unplayed; with a pending rate it does;
      (8) settings pending: the fake's game part finds every record played at its `jet2_calls_wait_played()`;
      (9) a waiting entry called in the next frame waits for the frame before too (the fake's device part has
      ended before the entry's function runs);
      (10) inline mode: `Swap` is the fake's whole function, and both copies of the flags follow.
- [ ] See them fail; implement; the whole `run.sh` passes (optimised, ThreadSanitizer, sizes, Vita compile check).
- [ ] Commit: `jet2 calls: Swap records the device's part of Present and waits only for the frame before`.

### Task 3: check mode looks one frame further (spec D22)

**Files:** `calls/read_check.*`, `engine.cpp`; test `tests/calls/test_read_check.cpp`.

- The reads noted in a frame are checked at the `Swap` after the next one, and emptied there; a waiting entry and
  an announcement check and empty everything, as now. `Swap` itself no longer checks the frame it ends.

- [ ] Failing tests: a range changed between its frame's `Swap` and the next `Swap` is counted once at the next
      `Swap`; a range changed after the next `Swap` is not; a waiting entry in the next frame counts it at once
      and the next `Swap` does not count it again; unchanged ranges count nothing.
- [ ] Implement; `run.sh` passes. Commit: `jet2 calls: check mode keeps a frame's reads until the frame after`.

### Task 4: the phases, the digest's ticks, the documents

**Files:** `jet2/port/device/phases.*` or `hooks.cpp` (where `jet2_phase_present_begin` and `_end` are),
`jet2/port/host/renderer.cpp`, the repository's `README.md` (the Jet2 port's options) and `AGENTS.md` (the device
thread's paragraph: the port has no README of its own); tests where those files have them
(`jet2/port/tests/device/`).

- `jet2_phase_present_begin()` and `jet2_phase_present_end()` do nothing when the caller is not the game thread
  (`jet2::calls`' own test of that), so the device part's calls of them leave the game thread's phases alone.
- The digest's tick function in `renderer.cpp` is `jet2_calls_ticks`.
- `README.md` and `AGENTS.md`: thread mode's frame in flight, `JET2_FRAME_IN_FLIGHT`, the switches that turn it
  off, the new part of the calls line, the 512 KB default.

- [ ] Failing test for the phase hooks (a call from another thread changes nothing), implement, the device suite
      and the calls suite pass. Commit: `jet2: the frame phases stay the game thread's; the digest reads the
      device's tick`.

Write your report to `C:\Users\jaylo\jsrf-wt\jet2.out\opt\impl\m30d-report.md`: the commits, each test command
with its last line, the list of `HostSkipDraw`'s statics, every bracket you had to place differently from the
table and why, everything this plan got wrong about the code, and every place where you are not sure the split
`Present` does exactly what the whole one does.

## After the tasks (main session)

1. Review, merge, the whole build, frozen as `gxm-m30e`.
2. Device, title 104 s: thread mode with flight (fps against the build before; waits a frame; frame wait; ring
   full; phases), `JET2_FRAME_IN_FLIGHT=0` as the control in the same batch, `--device-thread check` (0 changed, 0
   answers differing), the digest of a run with flight against one without
   (`jet2/port/digest/compare_runs.py`: same frames), pictures, a Razor CPU capture with symbols and a GPU capture.
3. Record, delete the run files, decide what the next limit is from the capture.

## Self-review notes

- Spec D18: Task 1 (brackets), Task 2 (who runs which part). D19: Task 1 (copies), Task 2 (`FrameFlags`, `Ticks`).
  D20: Task 2. D21: Task 1 (edit 6), Task 2 (flight off, `HostSkipDraw`). D22: Task 3. D23: the tests of Tasks 1
  to 3 and "After the tasks".
- Names used across tasks: `JET2_PRESENT_DEVICE/GAME/BOTH`, `jet2dev_present`, `jet2dev_frame_flags`,
  `jet2game_frame_flags`, `jet2game_tick_rate_pending`, `jet2_calls_wait_played`, `jet2_calls_ticks`,
  `PresentFrame`, `FrameFlags`, `Ticks`, `end_frame`.
