# M30c: the device thread, phase 2, first part: the waits of a frame (implementation plan)

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** In thread mode the game thread waits for the device thread once a frame (`Swap`), not about ten times, and
the ring and the state compare cost less, with exactly the same frames drawn.

**Architecture:** Five entries stop being waiting trampolines and become hand-written "split" entries with a
game-thread half: the vertex buffer lock (a buffer the game rewrites is dynamic, and its draws are recorded as `UP`
draws with a copy of their vertices), `Release`, `SetRenderTarget` and the two bar queries. Three entries become
direct. The ring publishes records in groups, and the state compare first compares the two arrays whole.

**Tech stack:** C++17 (portable core; PC tests with doctest in WSL, GCC and ThreadSanitizer), C++20 for the Vita
units (clang), Python 3 for the build (`jet2/port/build`, `jet2/port/calls/*.py`).

**Spec:** `docs/superpowers/specs/2026-12-23-m30-device-thread-design.md`, section 11 (D13 to D17). Read section 11
first, and D1 to D10 for what exists. This plan does not repeat the reasons.

## Global constraints

- **Nothing of Jet2 is copied into this repository.** Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`,
  `/mnt/c/Users/jaylo/jsrf-ref/Jet2` in WSL, HEAD 837fa76) has no licence file. We hold only our own new files, build
  scripts that compile the user's clone, and anchored text edits (a short anchor of Jet2's text plus our inserted
  text). Never modify the clone. Never write a copy of a Jet2 file inside the repository, also not under an ignored
  folder; a test that needs a patched copy writes it under `$HOME/.cache` or `/tmp` and deletes it.
- **No game data, generated sources or build output are committed.**
- **Exactness.** `inline` mode must hand the renderer exactly the frames it does today, and `thread` the frames
  `inline` does. No floating-point expression of Jet2's is rewritten. A record carries bytes, never a recomputed
  value. The fakes of the tests are our own model of what Jet2's functions do, written from reading them, not copies.
- **Jet2's text is changed only through the edit list** (`calls/calls_patches.py`), each entry with its reason, each
  anchor occurring exactly as often as the entry says (`calls/check_patches.py` verifies them against the clone).
- Human-readable code: descriptive names, small functions, one responsibility a file, a short comment on anything
  that is not obvious, with the spec's decision (`spec M30-D13`). No clever tricks where a loop does.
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

## The two groups

They are implemented at the same time in two worktrees. The main session merges them, builds the whole port and runs
the device checks ("After the tasks").

| Group | Worktree | Files it may change |
|---|---|---|
| A, the halves | `jet2-kept` (branch `claude/wt-jet2-kept`) | `jet2/port/calls/*` except `state_words.*`, `option.*`, `device_thread.*`, `spin.h`; `jet2/port/tests/calls/*` except `test_state_words.cpp`, `test_option.cpp`, `test_spin.cpp` |
| B, the ring and the compare | `jet2-ring` (branch `claude/wt-jet2-ring`) | `jet2/port/gxm/ring.*`; `jet2/port/tests/ring/*`; `jet2/port/calls/state_words.*`, `option.*`, `device_thread.*`; `jet2/port/tests/calls/test_state_words.cpp`, `test_option.cpp`; `jet2/port/README.md` (the option's default) |

A file outside your group's list is the other group's or the main session's: report a change it needs instead of
making it.

## Facts both groups use

### Jet2's functions this plan is about (`host/device.cpp` at 837fa76; read them there)

```
ULONG   D3DResource_AddRef(XResource * r)                      line 345: r->Common++; answers Common & 0xFFFF
ULONG   D3DResource_Release(XResource * r)                     line 350: null or a count of 0 answers 0; else Common--,
                                                               and at 0 (a created resource) it destroys; answers the new count
void    D3DVertexBuffer_Lock(XResource * buffer, UINT offset, UINT, BYTE ** data, DWORD)
                                                               line 437: *data = (BYTE *)buffer->Data + offset (the port's
                                                               edit list adds the announcement of buffer->Data before it)
void    D3DDevice_GetBackBuffer(INT index, DWORD, XHostResource ** out)        line 1936
LONG    D3DDevice_GetDepthStencilSurface(XHostResource ** out)                 line 1942
void    D3DDevice_SetRenderTarget(XPixelContainer * colour, XPixelContainer * depth)   line 1950
void    D3DDevice_SetStreamSource(UINT stream, XResource * buffer, UINT stride) line 2090
void    D3DDevice_SetIndices(XResource * indices, UINT base)   line 2094: base is s_baseVertex
static const VertexLayout & CurrentLayout()                    line 2294; layout.streams is a bit a stream
static uint16_t Fetch(UINT first, UINT count, const BYTE * up, UINT upStride)   line 3646
static bool DrawKept(...)                                      line 3794: needs layout.streams == 1
static void DrawIndices(DWORD type, UINT count, const WORD * indices, UINT base, const BYTE * up, UINT stride)   line 3877
void    D3DDevice_DrawVertices(DWORD type, UINT first, UINT count)             line 3916
void    D3DDevice_DrawVerticesUP(DWORD type, UINT count, const BYTE * data, UINT stride)   line 3926
void    D3DDevice_DrawIndexedVertices(DWORD type, UINT count, const WORD * indices)        line 3933
void    D3DDevice_DrawIndexedVerticesUP(DWORD type, UINT count, const WORD * indices, const BYTE * data, UINT stride)   line 3937
extern "C" float HostHudBar(void)                              line 3361
extern "C" float HostWindowBar(void)                           line 3373
static void HostSizeOf(UINT width, UINT height, UINT & hostWidth, UINT & hostHeight, bool & screenSized, bool scene)
```

`XResource` (`host/xd3d.h`): `DWORD Common` at 0, `DWORD Data` at 4 (`sizes.h` has `kResourceDataOffset`).
`XCOMMON_REFCOUNT` is `0x0000FFFF`.

Why the `UP` draw is the same draw (spec D13): `DrawVertices(type, first, count)` that is not kept does
`Fetch(first, count, nullptr, 0)`, `Expand(type, count, i -> i)`, `Submit(topology, attributes, count)`;
`DrawVerticesUP(type, count, data, stride)` does `Fetch(0, count, data, stride)` and the same two. With stream 0 the
only stream of the layout, `Fetch` reads `Data + first * stride + offset` in the first and `data + offset` in the
second, so `data = Data + first * stride` gives the same floats. `DrawIndexedVertices` is
`DrawIndices(type, count, indices, s_baseVertex, nullptr, 0)`: it finds the lowest and highest index, fetches
`base + lowest` for `highest - lowest + 1` vertices and expands `indices[i] - lowest`. The `UP` form
`DrawIndices(type, count, indices2, 0, data2, stride)` with `indices2[i] = indices[i] - lowest` and `data2` the bytes
of vertices `base + lowest` to `base + highest` finds a lowest of 0, fetches the same vertices and expands the same
values.

### The calls line (spec D12), after this plan

The parts it has now keep their wording and order. Two parts are added at its end:

```
...; check 0 changed; 7.0 dynamic locks, 27.4 draws copied 41.0 KB; 0 answers differing
```

`dynamic locks`: locks answered without a wait, a frame. `draws copied`: draws recorded as `UP` draws with their
bytes, a frame, and the bytes of vertices and indices copied, in KB a frame. `answers differing`: check mode's count
since the start (spec D16).

---

## Group A: the halves

### Task A1: the kind `split`, the three direct entries, the edits

**Files:** `calls/entries.py`, `calls/generate.py`, `calls/check_entries.py`, `calls/calls_patches.py`,
`calls/device_layer.h`, `calls/device_side.h`; tests `tests/calls/test_entries.py`, `test_build_step.py`,
`test_patched_calls.py`.

**Interfaces produced:**

- `entries.KINDS` gains `'split'`. Split entries: `D3DVertexBuffer_Lock`, `D3DResource_Release`,
  `D3DDevice_SetRenderTarget`, `HostWindowBar`, `HostHudBar`, each with a reason that names its spec decision.
  `D3DResource_AddRef`, `D3DDevice_GetBackBuffer` and `D3DDevice_GetDepthStencilSurface` become `direct` (reason:
  spec M30-D14).
- `generate.py`: a split name is renamed in `rename.h` like a waiting one, gets **no** trampoline, and has an index
  in `waiting_names.h` after the waiting C names and the waiting C++ names (the trampolines' indexes do not move
  relative to each other: C waiting first, as now).
- `entries.ADDED_BY_EDITS` gains `jet2dev_single_stream`, `jet2dev_bind_targets`, `jet2dev_bound_targets`,
  `jet2game_bar`.
- `calls_patches.py`, four new edits of `device.cpp` (find the anchors in the clone; each must occur once):
  1. After the end of `CurrentLayout()`: `extern "C" int jet2dev_single_stream(DWORD handle)`. For a program handle
     (`handle & 1`) it answers whether `HandleObject(handle - 1)` is an object whose `layout.streams == 1`; for an FVF
     handle it runs `LayoutFromFvf` on a local `VertexLayout` (never on `s_fvfLayout`) and answers the same test.
  2. After the end of `D3DDevice_SetRenderTarget` (inside the same `extern "C"` block):
     `void jet2dev_bind_targets(XPixelContainer * colour, XPixelContainer * depth)`, which stores `s_renderTarget`
     and `s_depthStencil` and sets `s_viewport` from `XDecodeTexture(s_renderTarget)` exactly as the last two lines
     of Jet2's function do; and `void jet2dev_bound_targets(XPixelContainer ** colour, XPixelContainer ** depth)`,
     which answers the two statics.
  3. In `ResetSizes`, after the line that takes the device's own reference to `s_depthStencil`
     (`D3DResource_AddRef((XResource *)s_depthStencil);`): `jet2_calls_targets_bound(s_renderTarget, s_depthStencil);`
  4. After the end of `HostWindowBar`: `extern "C" float jet2game_bar(const XPixelContainer * colour, int hud)`:
     `0` when `hud && s_menu`, when `s_wideScale >= 1.0f`, or when the target is not wide; else `HudOut()`. "Wide"
     is `HostSizeOf(info.width, info.height, w, h, wide, s_sceneTargets.count(colour->Data) != 0)` on
     `XDecodeTexture(colour)`: the value `ColourTarget` stores in a new target. It must not call `CurrentTargets`
     or `ColourTarget` and must not touch `s_colourTargets`.
  Each inserted function has a comment that says who calls it, on which thread, and the spec decision.
- `device_layer.h` declares the four added functions and the `jet2dev_` names of the split entries;
  `device_side.h` declares `void jet2_calls_targets_bound(void* colour, void* depth);`.

- [ ] Write the failing Python tests: the kinds of the eight entries; `rename.h` renames the five split names;
      `trampolines.S` has no trampoline for them; `waiting_names.h` gives them indexes after the others;
      `check_entries.py` accepts the kind; each new edit applies once to a patched copy made under `$HOME/.cache`
      (as `test_patched_calls.py` does today) and the patched text contains the four functions and the hook's call.
- [ ] Run `bash jet2/port/tests/calls/run_py.sh` and see them fail.
- [ ] Implement. Run `python3 jet2/port/calls/check_patches.py` the way `run_py.sh` does and the tests; all pass.
- [ ] Commit: `jet2 calls: split entries in the table, and four functions added to the device layer for them`.

### Task A2: the table of vertex buffers

**Files:** create `calls/buffers.h`, `calls/buffers.cpp`; test `tests/calls/test_buffers.cpp` (add it to `run.sh`).

**Interface produced** (namespace `jet2::calls`):

```cpp
// What the game thread knows of a vertex buffer (spec M30-D13).
struct BufferFacts {
    bool drawn = false;        // a recorded draw named it as stream 0
    bool dynamic = false;      // the game locked it again after a draw: its draws carry their bytes
    bool shared = false;       // it was bound to a stream above 0 once: never dynamic, since only stream 0 is copied
    uint32_t locked_frame = 0; // the frame of its last lock
};

constexpr uint32_t kDynamicIdleFrames = 120;   // a dynamic buffer not locked for this long is static again

class VertexBuffers {
public:
    // By the buffer's memory (its header's Data), so that two headers over the same memory share their facts.
    // Never null; the pointer stays valid until forget() of the same memory.
    BufferFacts* facts(uint32_t data);
    void forget(uint32_t data);                      // the buffer's last reference went
    void bound_above_stream_0(BufferFacts& facts);   // shared from now on, and no longer dynamic
    void clear();
    void next_frame() { frame_++; }
    uint32_t frame() const { return frame_; }
    // At a lock: true when the game gets its pointer without a wait (the buffer is dynamic). Otherwise the caller
    // waits, then calls locked_after_wait().
    bool lock_is_dynamic(BufferFacts& facts);
    void locked_after_wait(BufferFacts& facts);      // drawn and not shared -> dynamic from now on
    // At a draw from this buffer as stream 0: true when the draw carries its bytes. A dynamic buffer idle for
    // kDynamicIdleFrames becomes static here; a buffer that is not dynamic is marked drawn.
    bool draw_is_copied(BufferFacts& facts);
};
```

Both `lock_is_dynamic` and `locked_after_wait` store the frame in `locked_frame`.

- [ ] Write the failing tests: a new buffer's lock is not dynamic; lock, draw, lock: the second lock is not dynamic
      and after `locked_after_wait` the third is; a lock before any draw never makes it dynamic; `draw_is_copied` is
      false and marks `drawn` for a static buffer, true for a dynamic one, and false again (and `dynamic` cleared,
      `drawn` set) after `kDynamicIdleFrames` frames without a lock, but true at `kDynamicIdleFrames - 1`; a lock
      after that waits once and makes it dynamic again; a shared buffer never becomes dynamic, and a dynamic one
      that becomes shared is static at its next lock and draw; `forget` gives a buffer at the same address fresh
      facts; facts pointers of other buffers survive a `forget`.
- [ ] See them fail (no header), implement, see them pass.
- [ ] Commit: `jet2 calls: what the game thread knows of each vertex buffer`.

### Task A3: the lock, and draws that carry their bytes

**Files:** `calls/records.h`, `calls/replay.cpp`, `calls/recording.h`, `calls/engine.cpp`, `calls/engine.h`,
`calls/entry_points.cpp` (the stream, index and shader copies and the draws), a new
`calls/entry_points_resources.cpp` (the lock here; A4 adds to it), a new `calls/dynamic_draws.h` (the two pure
helpers below), `calls/sizes.h`, `calls/sizes_check.cpp`; tests `tests/calls/fake_device_layer.*`,
`test_thread.cpp`, `test_inline.cpp`, a new `tests/calls/test_dynamic_draws.cpp`.

**Interfaces produced:**

- Records: `LockVertexBuffer { header; void* buffer; uint32_t offset; }` (replay:
  `jet2dev_D3DVertexBuffer_Lock(buffer, offset, 0, &unused, 0)`), and
  `DrawIndexedVerticesUP { header; uint32_t type, count, stride, vertex_bytes; void* caller; }` whose tail is `count`
  16-bit indices, padded to a multiple of 4 bytes, then `vertex_bytes` of vertices (replay:
  `jet2dev_D3DDevice_DrawIndexedVerticesUP(type, count, indices, vertices, stride)` inside a `PlayedDraw`).
- `dynamic_draws.h`: `struct IndexRange { uint32_t lowest, highest; }; IndexRange index_range(const uint16_t*
  indices, uint32_t count);` and `void rebase_indices(const uint16_t* indices, uint32_t count, uint32_t lowest,
  uint16_t* out);` (count is at least 1 for both).
- `recording.h`: a way to write a record whose tail the caller fills in place, for the rebased indices:
  `uint8_t* reserve_record(RecordType type, const void* record, uint32_t record_bytes, uint64_t tail_bytes);` (null
  outside thread mode, and null after waiting for the device thread when the record is too large for the ring:
  the same two cases in which `write_record` answers false) and `void commit_record();`. `DeviceThread` is group
  B's file: put the two functions in `engine.cpp` over `gxm::Ring` access you add to `DeviceThread` **only** as two
  small forwarding members, `reserve(type, record, record_bytes, tail_bytes)` and `commit()`, and name them in your
  report so the main session knows `device_thread.*` changed in both groups.
- The game thread's copies, kept in every mode but `inline`: stream 0's buffer, stride and facts pointer
  (`SetStreamSource` with stream 0), the base vertex (`SetIndices`), the vertex shader handle (`SetVertexShader`).
  `SetStreamSource` with a stream above 0 and a buffer calls `bound_above_stream_0` for it: a draw by reference
  reads every stream at the replay, so a buffer that any other stream ever named must keep waiting at its lock.
  `engine.cpp`'s `start()` clears the copies and the table.
- `D3DVertexBuffer_Lock(buffer, offset, flags_a, data, flags_b)` (C name, our definition; spec D13):
  - off the game thread or in inline mode: `jet2dev_D3DVertexBuffer_Lock` at once;
  - facts dynamic (`lock_is_dynamic`): thread mode records `LockVertexBuffer` and stores `Data + offset` in `*data`;
    check mode calls Jet2's function and compares its pointer with `Data + offset` (a difference counts in
    `answers_differing`); neither waits nor looks at the list of reads;
  - else: `jet2_calls_enter_waiting(JET2_WAITING_D3DVertexBuffer_Lock)`, Jet2's function, `locked_after_wait`.
- `D3DDevice_DrawVertices` and `D3DDevice_DrawIndexedVertices`, after `sync_point()`, in thread and check mode on the
  game thread, when stream 0 has a buffer and `draw_is_copied(facts)`:
  - copyable (`stride != 0`, `jet2dev_single_stream(handle)`): thread mode records `DrawVerticesUP` with the bytes
    `Data + first * stride`, `count * stride` long, or `DrawIndexedVerticesUP` built with `reserve_record` (indices
    rebased by the lowest, then vertices `base + lowest` to `base + highest`); check mode makes the same `UP` call at
    once from a scratch copy built the same way, inside a `PlayedDraw`, and does not note the draw's reads. Count
    the draw and its bytes.
  - not copyable, or the record is too large (`reserve_record`/`recorded` answered no): the device thread has been
    waited for (do it for the not-copyable case with the same wait a too-large record uses); make the call by
    reference on the game thread as the entry does today.
  A draw with a `count` of 0 keeps today's path.
- Counters (`engine.h` `Counters`): `dynamic_locks`, `copied_draws`, `copied_bytes`, `answers_differing`.

The fake device layer gets `jet2dev_D3DVertexBuffer_Lock`, `jet2dev_D3DDevice_DrawIndexedVerticesUP` and
`jet2dev_single_stream` (a test sets its answer), and records for each draw the bytes it would read **at the time it
is called** (a test changes the buffer between the game's call and the replay to show the copy was taken at the
call).

- [ ] Write the failing tests. Pure: `index_range` and `rebase_indices` on hand-worked indices (lowest not 0, a
      repeated index, one index). Thread mode: (1) a buffer's first lock waits and answers `Data + offset`; (2) lock,
      draw, lock, lock: the last does not wait, the fake's `Lock` is called by the replay with the same buffer and
      offset, and `dynamic_locks` is 1; (3) a `DrawVertices(type, first, count)` from a dynamic buffer reaches the
      fake as `DrawVerticesUP(type, count, bytes, stride)` with the bytes the buffer had at the call, after the test
      overwrote the buffer before letting the device thread run; (4) the same for `DrawIndexedVertices` with a base
      vertex of 3 and indices whose lowest is 2: the fake gets indices less 2 and the vertices 5 to the highest + 3;
      (5) a two-stream layout (`jet2dev_single_stream` answers 0): the draw waits and reaches the fake as the
      by-reference draw; (6) a copy larger than the ring's largest record: the same; (7) a static buffer's draw is
      recorded by reference as today; (7b) a buffer bound to stream 1 once, then drawn as stream 0 and locked
      twice: every lock waits. Check mode: (8) the dynamic draw reaches the fake as the same `UP` call at
      once, and the lock of a dynamic buffer does not empty the list of reads (a changed range noted before it is
      still counted at the next waiting entry); (9) a fake `Lock` that answers another pointer counts one answer
      differing. Inline mode: (10) nothing is tracked: lock and draws are the fake's functions with the game's
      arguments.
- [ ] See them fail, implement, see them pass (optimised and ThreadSanitizer, as `run.sh` runs them).
- [ ] Commit: `jet2 calls: a lock of a dynamic buffer does not wait, and its draws carry their bytes`.

### Task A4: reference counts, render targets, the bars

**Files:** `calls/entry_points_resources.cpp`, `calls/records.h`, `calls/replay.cpp`, `calls/engine.cpp`,
`calls/sizes.h`, `calls/sizes_check.cpp`; tests `tests/calls/fake_device_layer.*`, `test_thread.cpp`,
`test_inline.cpp`.

**Interfaces produced** (spec D14, D15, D16):

- `sizes.h`: `kResourceCommonOffset = 0`, `kCommonRefcountMask = 0x0000FFFF`, checked against `host/xd3d.h` in
  `sizes_check.cpp`.
- `D3DResource_Release(resource)`: off the game thread or in inline mode Jet2's function. Else, when the resource is
  not null and its count is above 1: thread mode takes one off `Common` and answers the new count; check mode calls
  Jet2's function and compares its answer with that prediction. Otherwise (null, 0, or the last reference): the
  waiting path (`jet2_calls_enter_waiting`, Jet2's function), and afterwards `forget` the buffer table's facts for
  that address and clear stream 0's copy if it named it.
- The game thread's copy of the bound targets: `jet2_calls_targets_bound(colour, depth)` sets it (Jet2's
  `ResetSizes` calls it through A1's edit).
- Record `BindTargets { header; void* colour; void* depth; }` (replay: `jet2dev_bind_targets(colour, depth)`).
- `D3DDevice_SetRenderTarget(colour, depth)`: off the game thread or in inline mode Jet2's function, then set the
  copy from `jet2dev_bound_targets`. Thread mode, in this order: `AddRef` (Jet2's direct function) of `colour` when
  it is not null and differs from the copy, and of `depth` when it is not null and differs; the copy becomes
  (`colour` or the old colour when null, `depth`); record `BindTargets` of the copy; then for each old target that
  was replaced: count above 1 takes one off on the game thread, else wait for the device thread
  (`jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_SetRenderTarget)`) and call `jet2dev_D3DResource_Release`. Check
  mode: `sync_point()`, Jet2's function, then compare `jet2dev_bound_targets` with what the copy would have become
  (a difference counts one answer differing) and set the copy from the device's.
- `HostWindowBar()` and `HostHudBar()`: off the game thread or in inline mode Jet2's function. Thread mode:
  `jet2game_bar(copy of the colour target, 0 or 1)`, no wait. Check mode: Jet2's function, compared with
  `jet2game_bar`'s answer.
- The calls line gets its two new parts (`report.cpp`, `report.h`, `test_counters.cpp`); `frame_end()` calls the
  buffer table's `next_frame()`.

The fake device layer models the counts: `jet2dev_D3DResource_Release` on a count of 1 marks the resource destroyed,
`jet2dev_D3DDevice_SetRenderTarget` does Jet2's counting on fake statics, `jet2dev_bind_targets` stores them,
`jet2game_bar` answers a value the test sets and records the target it was asked about.

- [ ] Write the failing tests. Thread mode: (1) `Release` of a resource with a count of 3 answers 2 without a wait
      and never reaches the fake; with a count of 1 it waits, reaches the fake and the buffer's facts are gone;
      null answers what the fake answers after a wait; (2) `SetRenderTarget(a, d)` over bound `(b, d)` with `b` at
      count 2: `a`'s count rises by one at the call, `b`'s falls by one at the call, no wait, and the replay's
      `jet2dev_bind_targets(a, d)` comes after the draws recorded before it and before those after; (3) the same
      with `b` at count 1: it waits and the fake's `Release(b)` runs after the replay of `BindTargets`; (4) a null
      colour keeps the bound colour; an unchanged pair changes no count and still records `BindTargets` (Jet2 sets
      the viewport again); (5) `HostWindowBar` after `SetRenderTarget(a, d)` asks `jet2game_bar(a, 0)` before the
      device thread has played anything, and `HostHudBar` asks `(a, 1)`; (6) `jet2_calls_targets_bound` sets the
      copy. Check mode: (7) each of the four compares and counts a differing answer when the fake is made to
      disagree, and counts none when it agrees; (8) `SetRenderTarget` does not empty the list of reads. Inline
      mode: (9) all four are the fake's functions. The line: (10) `test_counters.cpp` expects the two new parts with
      hand-worked numbers.
- [ ] See them fail, implement, see them pass.
- [ ] Run the whole `bash jet2/port/tests/calls/run.sh` (optimised, ThreadSanitizer, the sizes check, the Vita
      compile check) and `run_py.sh`; all pass.
- [ ] Commit: `jet2 calls: reference counts on the game thread, SetRenderTarget and the bars without a wait`.

### Task A5: the documents

**Files:** `jet2/port/calls/README.md` if there is one, else `jet2/port/README.md` (the section on the device
thread); `AGENTS.md` only where it names the entry kinds.

- [ ] Say what a split entry is, name the five, and give the calls line's new parts. Commit:
      `docs: the split entries of the device thread`.

Write your report to `C:\Users\jaylo\jsrf-wt\jet2.out\opt\impl\m30c-a-report.md`: the commits, each test command
with its last line, anything this plan got wrong about Jet2's code and what you did instead, and every place where
you were not sure the half answers exactly what Jet2's function answers.

---

## Group B: the ring and the compare

### Task B1: the ring publishes in groups (spec D17)

**Files:** `jet2/port/gxm/ring.h`, `ring.cpp`; tests in `jet2/port/tests/ring/`.

**Interface produced:**

- `Ring`'s constructor gains `uint32_t publish_every = kDefaultPublishEvery` (8) after `wake_every`. `commit()`
  advances the producer's own position and publishes (the release store of `head_`) every `publish_every` records;
  `wake()` publishes as now. New `void publish();` publishes at once without waking. `drained()`, `drain()`,
  `end_frame()` and a full ring's wait behave as now (they `wake()` first, which publishes).
- The consumer publishes its position (`tail_`, with the check of the sleeping producer that `advance` makes now)
  every `kPublishPops` (16) popped records, whenever `front()` finds nothing, and at the start of `sleep()`.
  A padding record counts as one.
- The header's comment states the rule: a record is seen at most `publish_every - 1` records late unless the
  producer calls `publish()` or `wake()`, and a producer that stops for long must call `wake()` as before.

- [ ] Write the failing tests: (1) after one `commit()` with `publish_every` 4 the consumer's `front()` is null, and
      after the fourth it gives the first record; (2) `publish()` and `wake()` each make a single committed record
      visible; (3) the producer's `drained()` is false while a record is committed and unpublished, and `drain()`
      returns once the consumer has popped it (two threads); (4) the consumer's pops free room for a full ring's
      producer within `kPublishPops` pops and at once when `front()` finds nothing (two threads, a ring of 64 bytes
      or the smallest the tests use); (5) the existing tests pass unchanged with `publish_every` 1, and the
      two-thread stress tests pass with the default, under ThreadSanitizer.
- [ ] See the new ones fail, implement, run `bash jet2/port/tests/ring/run.sh` twice; all pass both times.
- [ ] Check every caller of `Ring` in `jet2/port/gxm` and `jet2/port/calls` (`grep -rn "Ring" --include=*.cpp
      --include=*.h jet2/port`): a place that waits for the consumer by anything but `drain()`, `end_frame()` or a
      full ring must call `wake()` first. List each caller and what you found in your report; change only files of
      your group, and report the others.
- [ ] Commit: `jet2 ring: records are published in groups, and so are pops`.

### Task B2: the state compare makes one pass first (spec D17)

**Files:** `jet2/port/calls/state_words.h`; test `jet2/port/tests/calls/test_state_words.cpp`.

- `StateShadow::flush` first asks `device::words_differ` for each array whole (146 words, 128 words; read
  `jet2/port/device/compare.h` for what it takes and how it handles a length that is not a multiple of its block)
  and returns when neither differs; the walk by blocks runs only for an array that differs, and emits exactly the
  runs it emits today.

- [ ] Write the failing test: a counting `emit` and a shadow equal to the arrays: `flush` emits nothing (passes
      today); then a test that would fail if the whole compare missed a difference in the last word of each array,
      in the first, and in a word past a 16-word boundary; the existing run tests stay. If `words_differ` cannot
      take the two lengths, extend the test first to show it, then fix it in `compare.h` (report that change: the
      file is outside your list, and the main session will look at it).
- [ ] Implement; `bash jet2/port/tests/calls/run.sh` passes.
- [ ] Commit: `jet2 calls: the state compare looks at each array whole before its blocks`.

### Task B3: the call ring is 256 KB by default, and publishes after a draw

**Files:** `jet2/port/calls/option.cpp`, `option.h`, `device_thread.cpp`, `device_thread.h`;
`jet2/port/tests/calls/test_option.cpp`; `jet2/port/README.md` (the option's line).

- `JET2_CALL_RING_KB`'s default is 256 (range unchanged).
- `DeviceThread::write` calls `ring_->publish()` after a record that can draw: `kDrawVertices`,
  `kDrawIndexedVertices`, `kDrawVerticesUP`, `kEnd`, `kClear`, `kEndScene`. Put the list in one small function in
  `device_thread.cpp` with a comment that group A adds a record type to it at the merge.

- [ ] Failing test for the default, implement, pass. A thread-mode test in your own file is not needed for the
      publish: say in the report how you checked it (the ring's tests cover `publish()`).
- [ ] Commit: `jet2 calls: a 256 KB call ring by default, published after each draw`.

Write your report to `C:\Users\jaylo\jsrf-wt\jet2.out\opt\impl\m30c-b-report.md`: the commits, each test command
with its last line, the list of `Ring` callers and what each needs, and anything you were not sure of.

---

## After the tasks (main session)

1. Merge both groups into `claude/wt-jet2-port`; add `kDrawIndexedVerticesUP` to B3's list; reconcile
   `device_thread.*`; run the calls, ring, device and sink suites.
2. Whole build, frozen as `gxm-m30d`.
3. Device, title 104 s, each a turn: thread mode timing (the calls line: waits a frame about 1 to 2.5, the new
   parts; fps against `gxm-m30c`'s 46.5); `--device-thread check` (0 changed, 0 answers differing); inline timing;
   check shots thread against inline with `bmp_pairs.py` (0 differing pixels).
4. Record the numbers in `jet2.out/opt/device-results-2026-12-22.md` and the ledger; delete the run files.
5. Write section 12 of the spec (the frame in flight: `Present` split) from those numbers, and its plan.

## Self-review notes

- Spec D13: tasks A2, A3. D14: A1 (direct kinds, edits 2 and 3), A4. D15: A1 (edit 4), A4. D16: A3, A4. D17: B1,
  B2, B3.
- Names used across tasks: `BufferFacts`, `VertexBuffers` (A2, used by A3 and A4); `reserve_record`,
  `commit_record` (A3); `jet2dev_single_stream`, `jet2dev_bind_targets`, `jet2dev_bound_targets`, `jet2game_bar`,
  `jet2_calls_targets_bound` (A1, used by A3 and A4); `LockVertexBuffer`, `DrawIndexedVerticesUP`, `BindTargets`
  (records); `publish()` (B1, used by B3).
- `device_thread.*` is changed by both groups (A3's two forwarding members, B3's publish): the main session merges it.
