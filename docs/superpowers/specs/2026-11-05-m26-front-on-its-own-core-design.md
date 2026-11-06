# M26: the Direct3D front on its own core (the call log)

Status: implemented 2026-11-05 on claude/wt-cpu3 (off by default); the device ABA passes (s85, below). Follows spec M18-D4 (the recorder: the front decides, the back produces), M23 (the front's
decisions behind the packet: 0.5 ms, not merged) and M25 (fork-join of update loops: about 0.5 ms on the device).

## Why

On the title's heavy window the game thread (CPU1) is CPU-bound at about 40.5 ms a tick: update about 12, draw about
28, while CPU2 idles about 24 ms of every draw phase (the 30-frame `phases:` lines of s80). The Direct3D front is the
largest single owner on that thread: 6.81 ms a frame (`game/front`, Razor census of s80 off-b), plus the adapters that
reach it (`run_adapter` 0.55). M23 moved only the front's *decisions* and saved 0.5 ms, because the rest of the front's
time is its per-call machinery and its first loads, which stay wherever the front runs. M26 moves the whole front, so
that its machinery and its loads run on another core. The game thread keeps only what the Xbox's D3D did at the call:
copy the bytes that go into the push buffer, and update the globals the game can read.

## Where the front's time is (s80 off-b, ms a frame)

`plan_draw` 1.79 (67% of it the first load of the index list), `snapshot_blocks_equal` 0.55, `TextureCache::bind`
0.31, `index_range_blocks` 0.29, `stream_zero` 0.28, the recorder's ring and check point about 0.7, the state entries
(`SetVertexShaderConstant`, `SetTransform` with its batch, `SetTexture`, `SetStreamSource`, `SetIndices`,
`DrawIndexedVertices`) about 1.2, the rest small. About 5,000 D3D calls a tick, nearly all of them `Set*` and draws.

## M26-D1 Modes

`--d3d-front inline|deferred|thread` (jsrf-native only; `inline`, today's behaviour, is the default).

- `inline`: every D3D row runs at its call, on the game thread.
- `deferred` (needs `--deterministic`): calls are logged as in `thread`, and the game thread runs the log itself at
  every drain (D2) and at the end of each `D3DDevice_Swap`'s drain. It is the identity test: a record that is not
  self-contained (a pointer the game changes after the call, a guest write that should have stayed on the game thread)
  changes the hash log or the frame digests against `inline`.
- `thread`: a front thread runs the log as it fills. Placement: the split worker's (CPU2 at 96 with CPU3 in use);
  unplaced on a desktop. It may run with `--deterministic` too: the front thread is a host thread that moves no virtual
  time, so its frames must be inline's (the race test of D7).

The log has one producer, the device's owner (the game thread, by `check_front_entry`'s stack range). A D3D call from
another thread runs as inline mode runs it and never touches the log, nor does a store into the shadow region made on
another thread (counted in the `d3d front:` line). Other guest threads do call the vblank wait, which the entry check
exempts: as a sync row on such a thread it drained the log and copied the mirror beside the game thread's appends, which
broke the bindings (devkit session s82: a GXM bank miss in the heavy scene; on the PC, mirror mismatches and
`drop_internal_ref` warnings in normal mode only).

## M26-D2 Row classes

Every D3D row has one class (`libs/xd3d8/src/replacements.cpp`; `tests/xd3d8/test_front_log.cpp` checks the counts, 38 sync, 32 game and 22 logged, and the class of each row named below):

- **logged**: the game thread runs the row's guest effects (D4), copies its captured bytes (D3) and the call into the
  log, and returns at once (every logged row returns nothing, which a static_assert holds: EAX is left as the adapter
  leaves it). The front runs the row's adapter from the record later.
- **sync**: the game thread drains the log (waits until the front has run every logged call, D5), then runs the row
  itself, as `inline` does. A row is sync when the game reads something it returns or writes (`Get*`, `Create*`,
  `Lock*`, `D3DResource_Release`, `Register`, `GetDesc`, `GetTile`), when it presents or waits (`Swap`,
  `BlockUntilVerticalBlank`, the raster status: a wait moves the virtual clock in deterministic mode, and front work
  run after it would read a later time, which changed frame digests when they were game rows), or when it changes
  resources or targets (`Reset`, `SetRenderTarget`, `CopyRects`, `SetTile`, the shader creations and deletions,
  `SetVerticalBlankCallback`, `SetGammaRamp`).
- **game**: rows whose whole effect is guest memory the game reads (the complex render-state setters but the two
  multisample modes, which re-run `SetRenderTarget`; the texture-state setters; `SetRenderState_Simple`): they run on the
  game thread at the call, and their shadow writes reach the front as store records (D4).

A logged row's call becomes sync for that one call when its effects would free memory (D4).

## M26-D3 Captured bytes

A pointer argument whose bytes the Xbox's D3D copied into the push buffer at the call is copied into the log at the
call, and the front's record points at the copy: `SetTransform` (64), `SetMaterial` (68), `SetLight` (104),
`SetViewport` (24), `SetVertexShaderConstant` and `SetPixelShaderConstant` (16 a register), `Clear`'s rectangles (16
each), `DrawIndexedVertices`' indices (2 each), `DrawVerticesUP`'s vertices and `DrawIndexedVerticesUP`'s indices and
the vertex range they name. Everything else the front reads in guest memory changes only after a sync row: resource
headers (D3D's `Register`, and the XGRAPHC header setters, which become drains, D5), vertex buffers (`Lock`) and
texture memory (`LockRect`, `LockBox`). The Xbox's own rule is the same one: a `Lock` waits for the GPU, and a game may
not change what the GPU still reads without one (spec M18-D4.11).

## M26-D4 Guest effects stay on the game thread

The front writes three kinds of guest memory the game can read: the D3D globals the game reads directly (the shadow
region `0x0019DCE0`-`0x0019E340`, notes 2026-10-02 §2), the resources' `Common` words (internal reference counts) and,
through a resource's destruction, freed memory. In `deferred` and `thread` mode each logged row's effects on them run
on the game thread at the call, from a binding mirror the game thread keeps (each stream's buffer and stride, the index
buffer, each stage's texture and format bits: exactly what the effects depend on). The front works on its own copy of
the shadow region (`Shadows` takes a base per view), and every write to the game's region in program order (a row's
effect, a game row, and the game's own stores, D6) is appended to the log as a store record, so the front's copy holds
at each call what the game's region held at that call. The front's part of a logged row writes no guest memory.

A drop of an internal reference that would destroy the resource (or its parent level's texture) turns the call into a
sync call: the drain runs every earlier call while the resource still exists, then the row runs whole.

## M26-D5 Drains

A drain waits until the front has run every record logged so far (`thread`) or runs them (`deferred`). The game thread
drains before every sync row, before the XGRAPHC header setters (`XGSetTextureHeader` and its siblings, which run
translated and rewrite headers the front may still read; XGCompressRect's seven DXT helpers are left out, the entry
drains), and again after a sync row's body when the body logged records (`end_sync`, so the front is idle while the region
is copied into its view). Entries run on the front thread while records are pending and on the game thread after a drain;
`check_front_entry` accepts the thread that holds the front, which a drain hands back.

## M26-D6 The game's own stores into the shadow region

The game stores into the region from about 38 wrapper functions (0x0014FC20-0x00151670, 0x00155EF0-0x00155FE0,
0x001564B0) and from the decompiled rows of the same functions (`render::set_stage_addressing`). The translator emits a
store whose constant address or displacement lies in the region through `JSRF_RC_SHADOW_STORE32`, which stores and, in
`deferred` and `thread` mode, appends a store record (`TRANSLATION_FORMAT` 11). The decompiled rows call the same hook.
`0x001564B0` forms its sampler pointers in a register (`MOV ESI, 0x0019DF20`); its stores are found by its address
register's constant origin, and the translator emits them through the hook too. A load needs nothing: every write to the
game's region happens on the game thread.

## M26-D7 Exactness

- `deferred` against `inline` on `fast_route213.txt` (deterministic, scrubbed): the hash log and `--frame-digest-log`
  equal for every frame (`integration_front_deferred`).
- A planted record that keeps a pointer instead of its captured bytes reads what the game wrote after the call
  (`detail::g_planted_uncaptured`, the planted case in `tests/xd3d8/test_front_log.cpp`).
- `thread` with `--deterministic` against inline: every frame digest equal (the race test; normal mode adds the other
  guest threads, so PC normal-mode runs check the `d3d front:` line's mirror mismatches, 0 at every drain).
- `thread` on the device: the probe images of every leg are identical (dHash 0) to `inline`'s.

## Pass rule

Kept when the device's Razor game-thread time on the title's heavy window drops by at least 3 ms against `inline` in an
ABA, with the exactness checks clean.

## Device results (2026-11-05, title heavy window t1413-1683, fast_route213, catch-up 1, Razor CPU)

ABA on one SELF per session (inline, `--d3d-front thread`, inline). Game thread = Razor's scheduled ms a frame; draw =
the steady 30-frame `phases:` lines.

| Session (arm) | Inline game thread | Thread game thread | Draw inline → thread | What changed |
|---|---:|---:|---:|---|
| s81 (m26) | 42.1 | (boot failed) | | the 4 MiB log did not fit the Vita's image area (ends 0x00400000) |
| s82 (m26b) | | (GXM bank miss) | | other guest threads' vblank waits drained the log beside the game thread |
| s83 (m26c) | 40.71 | 43.09 | 29.5 → 32.0 | exact, but the log cost more than the front saved |
| s84 (m26d) | 41.27 | 39.79 | 29.8 → 28.1 | cached room, snapshot-range stores, a 128 KiB log |
| s85 (m26e) | 41.00, 40.94 | 37.68 | 29.5 → 25.8 | word invokers, inlined hooks, a 200 us spin |
| s86 (m26e) | 41.10, 39.92 | 37.74; 37.17 with `--split-updates on` | 29.5 → 25.8 | the same arm again, and M25 on top |
| s87 (m26f) | 41.19, 40.53 | 37.32 with `--split-updates on` | 29.5 → 26.2 | joined store records (71% fewer on the PC): no change on the device |

s85 passes the pass rule (3.32 ms). The front thread takes about 21 ms a frame of CPU2 (spin included); the drain
check found 0 mirror mismatches. The probes at frames 1900 and 2300 differ from inline's only in the talking
character's pose, as two inline sessions differ from each other: that scene's animation follows real time in normal
mode, so frame N's pose moves with the frame rate; frame 900 is identical, and exactness rests on the deterministic
digests (deferred and thread against inline).

## Rulings (the whole-branch review, 2026-11-05)

- `--split-updates on` requires the random-number and task-manager rows too: their worker stops live only in the
  decompiled rows (`split::refuse_on_worker`).
- The front thread takes the split worker's CPU four levels below it, so a worker posted while the front spins after a
  Swap's drain preempts it.
- Unguarded premises, recorded rather than enforced: resource headers change only through D3D's rows or the XGRAPHC
  setters (drained), and vertex and texture memory only after a Lock (sync); a store into the region through a pointer a
  flagged function received from another function is missed (in this XBE only 0x001564B0, flagged, forms one, and the
  D3D functions that do are all replaced).

## The fast D3DVertexBuffer_Lock (2026-11-05)

The `d3d front:` line's per-row drain time (s94) put `D3DVertexBuffer_Lock` at 0.54 ms a frame of the game thread's
waits, three quarters of all its drains: each Lock drained the whole log. A Lock needs two things done before the game
writes the buffer: the front has read it for every draw logged before (it reads stream 0 where it lies,
`EffectStreamDraw`), and the front's plan for the write (`prepare_buffer_write`: a freeze of runs named in place, a wait
for the GPU) has run. The plan is empty when the same buffer was locked in this front frame or the one before, since no
draw since may name it in place (`ResidentBuffers::may_name`), and no buffer memory was freed since (a new buffer at the
same address starts with no history; `ResidentBuffers::frees`). The game thread knows both: the front frame and the
frees as of the last sync row (Swap, the only call that moves the frame, is one), and its own history of each buffer's
Locks. Then the Lock (`front_rows.h` `LockEntry`, `LockWords`) waits only until the front has run the last draw logged
from that buffer (a 512-slot direct-mapped table of read positions; an evicted slot's position joins a floor every fast
Lock waits for), puts the front's bookkeeping in the log as a record, and returns the pointer. The front counts a
bookkeeping record whose plan was not empty as a fast-lock fault, which must read 0 (the `d3d front:` line;
`integration_front_deferred` checks it). Other Locks stay sync rows.

Device result, s95 (ABA, `--d3d-front thread`, the title's heavy window): every Lock took the fast path (2,296 in 600
frames), 0 faults; the game thread's waits fell from 420 to 267 ms over those 600 frames (the Swap's drain grew from 44
to 61 ms, the front's backlog meeting it there), and the draw phase fell about 0.55 ms a tick in every steady phase line
(update + draw 35.89-38.03 against 36.46-38.72 in both base legs). Razor's scheduled time for the game thread did not
move: the game thread's waits spin, so they count as scheduled.

## Stores carried by the next call (2026-11-05)

The game's stores into the snapshot range were one store record each, joined while the record was the log's last
(`extend_store`): about 4,250 stores and 850 records a frame, 0.75 ms of the game thread (s95: `append_store`,
`extend_store`, `front_shadow_store`). The front needs the region's bytes only as they are when it runs the next call, so
a store now marks its 8-byte chunks (137 chunks, a 3-word mask) and the next call record is preceded by one store record
per run of marked chunks, copied from the game's region then (`FrontLog::mark_store`, `flush_stores`). A sync row copies
the whole region into the front's view at its end and clears the marks; `front_drain()` flushes them first. Several
stores to one slot between two calls become one copy of its last value, which is all the next call can read.

Device result, s97 (ABA against main 2d559828, `--d3d-front thread`): the store path's functions fell from about 1.03 to
0.72 ms a frame (`flush_stores` 0.18, `front_shadow_store` 0.21, `reserve` 0.31 against `extend_store` 0.34,
`append_store` 0.27, `front_shadow_store` 0.13, `reserve` 0.28), and the draw phase about 0.15-0.25 ms a tick in the
steady phase lines. The first version (s96) was 0.4 ms a tick slower: its flush walked the mask a bit at a time before
nearly every call, and its marking divided 64-bit chunk numbers, a library call on the Vita's 32-bit ARM. The mask is
now 32-bit words, scanned a run at a time.

## The game thread's record writes (2026-11-05)

s98's instruction samples split `append_call` (0.97 ms a frame): about 40% in the stores of the record's header and
arguments to ring lines the front's core held last, about 30% in call overhead; `reserve` (0.29 ms) was nearly all its
prologue and epilogue, which save nine registers for the slow path. `reserve`'s common case (room, no wrap) is now inline
in `front_log.h` and hints the ring 256 bytes ahead for writing (`__builtin_prefetch(..., 1)`), the wait and the wrap
`reserve_slow`. s99 (ABA): the logging functions 1.57 ms a frame against 1.66 and 1.77 in the base legs, the draw phase
within the base legs' drift. The prefetch did not remove the store stalls; the record writes stay the game thread's
largest logging cost.

## With the overlapped draw thread (M19; 2026-11-06)

`--d3d-front thread` now combines with `--draw-thread overlap`. Overlap already moves the D3D front's owner between the
game thread and the draw thread at each post and join (`take_front`, `restore_front`), and the log's single producer is
that owner (`owner_front_log`), so the draw thread produces the log while a job runs and the game thread between jobs;
the post and join hand the producer's state over. The update's deferred calls (overlap's `install_deferred_calls`) are
made by the draw thread as owner, and the update's own stores into the region during a job are counted as stores off the
game thread (as many as the deferred calls). Serial draw-thread mode stays refused (the game thread waits for the draw),
as does deferred (it needs `--deterministic`, which the draw thread refuses).

Where the front runs: the draw thread has CPU2 and the recorder CPU3, so the front goes beside the game thread, four
levels above it (s105: below it, the front was held off by the update and the draw thread's fast Locks waited 33.2 s in
the 240 s title leg, 2.85 ms a frame; above it 3.8 s, and the title ran 22.9-23.9 fps against 22.7-23.2). On the recorder's CPU (s102) the front and the recorder, two
consecutive stages of every frame, ran one after the other: the title fell from 22.6 to 20.3 fps. Beside the game thread
(s103, ABA on the title's heavy window, `--overlap-copies on --overlap-skip-draw on --overlap-tick-budget 0`, catch-up 3):
22.7 fps over the capture against 21.8 and 21.5, steady lines 23.0-23.4 against 22.2-22.7, the draw thread 24.5 ms a frame
against 30.0 and 30.8, about 35 ticks a second. PC (title and Dogenzaka stage, 8,495 and 28,294 jobs): mirror mismatches,
fast-lock faults and records outside a replay 0.
