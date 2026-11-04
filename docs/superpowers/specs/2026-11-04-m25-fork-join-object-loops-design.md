# M25: per-object loops on a second core (fork-join), exact by construction

Status: design, 2026-11-04. Evidence: spec M22 "Session s68-s72" and the s73-s78 sessions below. Scratch tools (not
committed): `m24.out/s74` (device task-method timers and the guest-stack sampler), `m24.out/s78` (the instance census).

## Why

The user dropped the overlap (2026-11-04: "Forget about overlap. We need to do a full-on CPU and shader optimization"),
then asked for "taking the parts that can be safely split with no race conditions, and things that can be optimized
specifically for the platform". On the title's heavy window the game thread (pinned to CPU1) is CPU-bound at about
41 ms a tick in steady state (update about 12, draw about 29), while CPU2 is idle about 40 ms a frame and CPU3 about 22
(the game's thread census, s77). The overlap failed because the draw shares game objects with the next update; M25
splits work *inside one phase*, between instances of one task class, where nothing else runs.

## Where the time is (device, s74 and s77)

A guest-stack sampler (a thread that reads the game thread's guest ESP every ~200 us and counts the return addresses
the translation pushes) and per-method timers in the native walks give the steady shares, ms a tick:

| Work | ms | Note |
|---|---:|---|
| `0x74CB0` stage geometry (draw passes 0x4, 0x8, 0x100, 0x8000) | ~9.8 | 55% of its samples inside `D3DDevice_DrawIndexedVertices` |
| outside any task method (phase code, the collision step `0x1D920`) | ~6.8 | the collision step about 3 |
| `0x82770`, `0xAD040`, `0xC3A60` (draw) | ~3.9, ~3.8, ~3.4 | |
| `0xAD7C0` (update, 29 instances) | ~2.3 | |

`0x25310`'s apparent 10 ms is the file loader (`vsprintf` path building, `0x17CE68`; reads through `0x145F8B`) inside
1.3 s loading stalls, not a steady cost.

## The instance census (s78)

A Linux build of `jsrf-native` over TrackedMemory (`-DJSRF_RECOMP_TRACK_WRITES=ON -DJSRF_RECOMP_TRACK_LOADS=ON`),
`--replacements none` so the matrix helpers run as translations, wraps each class's method slot and records every
instance's loads and stores by 4-byte word (its own stack left out), for ticks 1413-1683 of `fast_route213`. Two
instances of one class in one tick conflict on a word when one writes it and the other reads or writes it; a word is
*carried* when an instance reads it before writing it.

| Class (phase) | Instances a tick | Conflicts beyond the matrix state |
|---|---:|---|
| `0xAD7C0` (update) | 29 | the collision world's list tails `0x0022FCF0`, `0x0022FD08`, `0x0022FD10` (world `0x0022FCE8` +0x08, +0x20, +0x28, appended by `collision::add_entry` 0x000162A0); 100 heap words in at most 7% of pairs, the `next` links between consecutive appenders (28 of 406 pairs is 6.9%) |
| `0xADD20` (late update) | 29 | 20 heap words in at most 7% of pairs |
| `0x62F50` (update) | 8.5 | 13% of pairs conflict at all |
| `0xAD040` (draw) | 59 | the matrix module's words `0x00264C88`-`0x00264C9C` (24% of pairs); ~1,075 heap words, 366 carried (state caches, at most 7% of pairs); 1.2 D3D shadow reads an instance |
| `0xBBA40` (draw) | 26 | the same shape as `0xAD040` (14% of pairs) |
| `0x64E30` (draw, emitters) | 17 | matrix state; a few globals and shadow words in under 4% of pairs |
| `0xBDFD0` (draw) | 37 | matrix state in 24% of pairs only |

The matrix state is in every class: the stack page (`0x04020xxx`, written before it is read: temporaries), the current
cell `0x00264C10` (matrix.h: push and pop move it) and the result dword `0x00264BB4` (math.h). No class's instances
call the heap allocator in the window (no allocator words conflict).

## M25-D1 Per-thread matrix state

A fixed list of guest addresses is *thread-private*: the matrix block's cells `0x00264C04`-`0x00264C10`, the result
dword `0x00264BB4`, and the block they name. On the game thread they are the addresses themselves. A worker has its own
block (a second matrix stack in the arena, the size the game's constructor allocates) and its own cell and result words.
The translation reaches them by constant address, so the translator emits those accesses through the Cpu's private
remap (`TRANSLATION_FORMAT` raised, fixtures regenerated); decompiled code reads them through `game::global`, which
takes the same remap. Everything else stays shared.

## M25-D2 Staged collision appends

A worker's `collision::add_entry` (0x000162A0) appends to an instance-private chain instead of the world's lists; at
the join, the chains are spliced onto the world's lists in instance order, so the lists, their `next` links and the
last links are byte-identical to the serial run's.

## M25-D3 The fork-join

The native update walk finds a run of sibling tasks whose +4 method is a split class, with no children between them
(checked per run; a run that has any is not split). The game thread runs the run's first half and posts the second half
to a worker thread on CPU2 (common queue, a pinned worker), then waits for it before the walk goes on. The worker has its
own `Cpu` and guest stack. A run shorter than a threshold, or an instance that would call anything outside the class's
measured footprint (the heap, the kernel, D3D), runs on the game thread.

## M25-D4 Exactness

- The deterministic hash compare: in deterministic mode the split runs both halves on the game thread, in order,
  through the same code (private remap, staged appends), so the hash log must equal the serial run's.
- The race check: the instance census run against the split path finds no word written by one half and touched by the
  other outside D1/D2's lists.
- Normal mode on the device: the identity of `--frame-digest-log` against serial over the route.

## M25-D5 The draw side (after D1-D4 are measured)

Draw classes also call D3D, whose calls must reach the front in the serial order, and carry render-state caches
between instances. The extension records each worker instance's D3D calls with their argument views and replays them on
the game thread at the join, in instance order; the carried caches decide whether a class qualifies. Not in M25's
first build.

## Pass rule

Kept when the device's Razor game-thread time drops by at least 1.5 ms on the title (the update classes' combined
~3.6 ms over two cores) with the deterministic and frame-digest checks clean; the draw side is judged on its own.
