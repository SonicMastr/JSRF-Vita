# M21: draw production off the game thread (the user's choice of 2026-10-21)

## Why

Asked for the single biggest game-thread gain, the options were (1) moving draw production to another core, as MH3's
Vita port did ("deferred model preparation": the game thread records items, a render thread expands them; 46.3 to
37.5 ms on its game thread), (2) decompiling the hot set (spec M20), (3) the M19 overlap. The user chose (1) and
stopped M20's waves.

On the PS Vita the title's game thread takes about 40 ms a frame. Its draw phase is about 26 ms of that (task timings on
the device, 2026-10-21): the stage draw (0x00074CB0's passes) about 16 ms, of which pass 0 (0x0006B6A0) is about 11 ms,
about 235 mesh draws a tick through the material record (0x0005C840) and the render library (0x0014D000-0x0016C000) into
D3D. With D3D recording discarded, pass 0 takes 6.4 ms: about 4.9 ms of it is the D3D work its draws cause. The D3D
front (xd3d8, on the game thread) costs about 9.1 ms a frame in all (Razor, p31cpu).

## What can move, exactly

The draws after a stage pass depend on the D3D state it leaves, and the game thread makes its next D3D call right after
the pass returns; so the pass itself cannot run beside the game thread and stay exact. Measured on the PC (2026-10-21,
a diagnostic around each pass): a pass leaves a small, regular footprint in guest memory (two render-state slots, the
index-data shadow, four renderer cache globals, two statistics counters) and in the front's state (the last mesh's
textures, stream, indices, vertex shader and world transform, some render states). What it leaves depends on the
frame's visible set, so it cannot be predicted exactly.

What can move exactly is the work behind each D3D call that nothing on the game thread reads back: the front's host-side
decisions and production. That is MH3's cut, one layer lower: its game thread recorded GX-level items in order and a
render thread replayed them; order makes state continuity automatic.

## M21-D1 Phase 1: the front thread

- **The split.** Each xd3d8 entry is divided into what the game thread must see at once and what can wait:
  - *now, on the game thread:* the guest-visible effects (the shadow writes the game reads back, such as the
    index-data shadow 0x0019DED4 the render library reads right after `SetIndices`; reference counts; the dirty
    bits), every result the caller reads (`Create*`, `Lock*`, `Get*`, the vblank wait), and a capture of every guest byte
    the deferred part reads that the game may change before it runs;
  - *later, on the front thread:* the rest, in call order: the state tracking, the draw planning (`plan_draw`: the
    index range, the range checks, the pipeline and pixel keys), the texture binds, and the packets the back (the M18
    recorder) consumes.
- **What a capture holds.** The call's arguments; for a draw, the render-state block when it changed since the last
  capture (the 1,096-byte compare stays on the game thread and is the capture's test); an index list by reference when
  it lies in a D3D-created index buffer that the front tracks as unwritten (the resident-buffer rule of spec M18-D4.11,
  extended to index buffers, with a Lock or a free as the write), else copied; vertex data as the front stages it now.
- **Entries the game thread waits on.** An entry whose result depends on deferred state (a `Get*` of front state)
  drains the front thread first. Each one is listed in the entry table with its measured frequency; a frequent one gets
  a game-thread mirror of the value instead.
- **The entry table.** Every one of the 92 entries (`libs/xd3d8/src/replacements.cpp`) gets a row: its now part, its
  deferred part, its captured bytes. The table is the design's core deliverable and is written before code.
- **Thread placement.** The front thread joins the recorder's core (CPU2, spec M18-D5): the back already consumes the
  front's packets there; the two are one producer-consumer chain.

Measured ceiling (p31cpu, game-thread ms a frame): `plan_draw` 2.36, the index scan 0.34, texture binds, stream setup,
bind planning, refusals and resident notes about 1.3 move; the state compare 0.68, ring writes about 1.0, constant and
transform copies about 0.56, entries, adapters and shadow writes about 1.5 stay. About **4 ms** off the game thread.

## M21-D2 Phase 2: the render library on the worker

The render library's own per-draw logic (the device's transform, stream, shader and draw methods, now decompiled in
`game/src/render/`, spec M20) runs between the game code and D3D. If nothing on the game thread reads the render
device's object (at `[0x00265110]`) or the state those methods keep, its calls can be captured at the library's boundary
and run on the worker with the front: about 2-4 ms more. The gate is an ownership analysis: every reader of the device
object's fields and of the library's globals, in the decompiled and the translated code. Phase 2 is designed after
phase 1 is measured.

## M21-D3 Verification

- `--front-thread off|inline|thread` (`off` today's path; `inline` the split with the deferred part run at once on the
  game thread; `thread` the front thread). `inline` and `thread` must write hash logs and `--frame-digest-log` equal to
  `off`'s (the M18 identity rule for the recorder's modes).
- Device: the title's heavy window, Razor CPU capture, the game thread's ms against `off` in one session (M18 pass
  rule 3).

## Not in this milestone

- Running the game's draw phase or the stage passes beside the game thread (they leave state the next calls read).
- Changing what is drawn.
