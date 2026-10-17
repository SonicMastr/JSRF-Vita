# Frame arenas and the Vita's newlib heap (2026-10-17)

Why `jsrf-native` died at an arena reservation after the render thread held a frame for about 9 s, how the arenas
grow, and the fix (fixed recordings, kept for the whole run, with a bounded absorption). Evidence is from the code, the
PC with the Vita's queue (`--recording-budget 3`), and the devkit.

## The failure

Three diagnostic builds died at about frame 1,329 of `fast_route213` while the render thread was in a 9 s
`execute`: the timing harness writes the frame-1329 probe image to `ux0:`. The symbolized stack, on the game thread, was
`D3DDevice_Clear` -> `open_frame` -> `FrameList::reserve` -> `reserve_frame_arena` -> `operator new`. newlib reported
about 62 MB obtained and about 27 MB free in the 64 MiB heap (`host_native/vita/budget.h`): not exhausted, fragmented.
Production control builds passed 12 timing runs that day, so the margin is thin, not absent.

## How a frame's arena grows

A frame's arena (`FrameList::arena_`) is one `std::vector<uint8_t>`: vertices and indices of its draws, 4-byte aligned
(plus owned texture snapshots in `shared_ptr` storage that is not part of the arena). One contiguous allocation.

1. **At the first draw or clear** (`xd3d8` `open_frame`): the queue hands out storage (`FrameQueue::acquire_frame`); the
   frame is reset (capacity kept); if its capacity is below the previous frame's draw bytes, `FrameList::reserve`
   asks for the next MiB bucket above them (`last_frame_draw_bytes`, 1 MiB quantum in `arena_reserve.h`). A cleared
   arena is freed first, so the new block needs one arena's room, not two.
2. **While recording** (`FrameList::append`, `allocate`): when a range does not fit, the arena regrows to
   `max(needed, 1.5 x capacity)`, rounded up to MiB. The arena holds bytes then, so `vector::reserve` allocates the new
   block, copies, and frees the old one: old and new coexist (5 MiB -> 8 MiB needs 13 MiB at once).
3. **At recycling** (`FrameQueue::recycle_locked`): one spare is kept, the one with the larger arena. A second frame
   that comes back before the spare is taken is discarded (freed), and its recording allowance goes back to the
   producer, whose next `acquire_frame` is a fresh `FrameList` of capacity 0, so step 1 allocates its arena from
   nothing.
4. **At a drop** (`FrameQueue::push` -> `FrameList::absorb_resources`): the dropped frame's texture commands, and its
   passes on target textures with their draws' bytes (`append`, so step 2), are copied into the next frame, which is
   already complete. That frame can be dropped next, and its absorbed passes then go into the one after it. Passes
   pile up in one frame for as many drops as happen in a row.

## How often it reallocated, and why a stall makes it worse

Measured on the PC (`jsrf-native`, `--renderer gles2 --gpu-vertices`, the Vita's queue `--recording-budget 3`, the warm
snapshot, `--render-stall 1329:9000`), counters from `rhi::arena_stats()`:

| | before the fix | after |
|---|---|---|
| arena allocations when the stall begins (frame 1,329) | 33 (16 fresh, 17 regrowths of a populated arena), 19 of 1 MiB or more | 3 (the three recordings) |
| allocations during the stall | 1 more | 0 |
| largest allocation / largest old + new | 8 MiB / 13 MiB | 8 MiB / 0 |
| allocations by frame 2,034 | not logged (no slow execute after the stall in that run) | still 3 |
| frames over their reservation | n/a | 0 (largest frame 5,260 KiB of arena, 605 draws, 1,144 KiB of draw vector) |

So the arenas are not allocated once and reused: three owners rotate through 1, 2, 3, 5 and 8 MiB capacities, each
growth a new contiguous block, and each freed block a hole that the game's own allocations (textures, the render
thread's GL objects, file buffers) may fill before the next big request.

A long render stall makes it worse in three ways:

* **It freezes the rotation, then releases it in a burst.** With the Vita's queue (3 owners) the game thread blocks in
  `acquire_frame` while the render thread holds the probe frame (a null-renderer PC run: 154 drops before the stall, none
  during it; the GLES2 run: 1 more allocation across it). All three recordings are alive at full size, and when the render thread returns the
  held frame, two come back before the next acquire: step 3 frees one and the producer's next `acquire_frame` is a fresh
  8 MiB reservation, against a heap the render thread has used for 9 s (a 640x480 readback, the BMP, file buffers).
  That is the allocation in the crash stack: a reserve of an empty arena.
* **Drops in a row regrow one frame without bound** when the queue is not blocked (a desktop; any host after the
  stall). The new test `a long stall cannot grow the pending frames` pushes 200 frames that each draw 100 KB into a
  target texture with nothing popped: the surviving frame's arena holds the passes of about 198 dropped frames, over
  19 MB, each growth a 1.5x populated regrowth. `fast_route213` has no passes on target textures up to frame 2,000 (the
  run absorbed 538 frames with nothing to move), so this was not what killed the route, but the same code runs for any
  scene that renders to a texture (the character select's portrait).
* **The draw vector regrows the same way.** `draws_` is a contiguous vector of `DrawCall` (1,144 bytes each); the
  largest frame of the route has 605 draws (about 700 KB), and absorption inserts moved draws at its front.

What I could not reproduce: the failure itself. The PC has no newlib heap, so the evidence on the PC is the allocation
sequence (sizes, coexistence, counts) and the model above; the devkit runs below are the test of the fix.

## The fix

Options considered:

* **(a) Reserve each recording once at a fixed capacity that bounds every frame, and cap absorption with a counted
  policy.** Chosen. No allocation after the first three frames, none of the sizes can drift, and the policy is
  testable on the PC.
* (b) Chunked arenas of fixed blocks from a pool. No allocation ever grows and none is large, but every consumer reads
  the arena as one contiguous run through `frame.arena().data() + offset`: the GLES2 and SDL GPU backends, the GXM
  geometry plan, `native_vertices`, `validate`. About 25 sites would change, and a vertex or index range would need to
  stay inside one chunk (padding to the next chunk, or a dedicated chunk for the large ones). Too much surface for a
  fix that (a) makes unnecessary.
* (c) Arenas in a memblock outside newlib's heap. The same fixed slots as (a) but with a private allocator and a
  smaller newlib heap; after Console Size mode's guest block only 6 MiB of user RAM is free, so the memory would have to
  come out of the heap. It is the right place for spec M17-D3/S6's GPU-mapped arena later; (a)'s slots can move there
  unchanged, since `FrameReservation` is the whole interface.

What changed (`libs/rhi`, `host_native`, `host_common`):

* `rhi::FrameReservation { arena_bytes, draws }` on `FrameQueue`. A fresh recording reserves both when it is acquired,
  so the three Vita recordings are allocated in the first frames of the run, while the heap is whole, and are all the
  same size. `host_native/vita/budget.h`: 8 MiB and 1,024 draws each, 24 MiB of arena and about 3.4 MiB of draw
  records. 8 MiB holds the largest frame measured in any route (7.9 MiB in `new_game` with CPU vertices; 5.3 MiB in
  `fast_route213` with GPU vertices); 1,024 draws hold fast_route213's 605.
* `recycle_locked` keeps every recording that comes back in a spare list when a reservation is set, and `acquire_frame`
  takes from it before it spends the fresh budget. A recording is never freed and replaced: exactly `fresh_recordings`
  are ever allocated (the new test `a reserved FrameQueue keeps every returned recording...` failed with 4 allocations
  for 3 recordings before this).
* `FrameList::absorb_resources(dropped, AbsorbLimits)`: with a reservation the queue passes the receiving frame's arena
  and draw-vector capacities as the limits, so absorbing never regrows it. Texture commands (create, update, destroy)
  always move (ruling R4); a legacy update whose bytes lie in the dropped arena is copied whatever the room and
  counts against it. The passes on target textures are tried from the newest back; the first that does not fit and every
  older one are discarded and counted (a newer pass overwrites what an older one drew into the same target, and passes
  are never kept with a gap). A discarded target shows its previous contents until the next executed frame
  redraws it; a target that the route draws only once, in a dropped frame whose successor has no room, would stay
  stale. With the 8 MiB reservation the room is the unused part of an arena that holds at most 5.3 MiB in the measured
  route, so that needs a stall long enough to drop frames in a row AND a scene that renders to textures, which only the
  PC (no blocking) can reach.
* The unchanged parts: `--probe-frames` frames are never dropped (M5-D8), resource forwarding when frames drop, FrameList
  offsets and 4-byte alignment, the queue's capacity of two, the ten-second watchdog, and desktop behaviour (a queue
  without a reservation is the old queue, plus the counters).
* A frame that outgrows its reservation still records, by growing as before, and is counted. It does not fail.

Developer options (README): `--render-stall <frame>:<ms>` (both hosts), `--recording-budget <n>` and
`--recording-arena <MiB>` (`jsrf-native`: a desktop with `3` and `8` is the Vita's queue). `rhi arena:` log lines after
any `execute` slower than 100 ms and around `--render-stall`; on the Vita a `Vita heap` line (newlib obtained, in use,
free) with each.

## Decision for the spec

None needed: this keeps the M15 memory note's bounded queue (three fresh acquisitions, then recycled storage) and the
rendering rules in AGENTS.md. One proposal for the next time the queue is touched: superseded target passes (an older
pass on a target that a newer pass clears entirely, and that nothing samples in between) could be dropped exactly, so
that a discard under the cap loses nothing. It needs a scan of the draws' texture bindings between the two passes; the
cap alone is the safest variant and is what is implemented.

## Verification

PC: both presets' `jsrf_tests` pass in full (x64 1,827 cases, x86 1,966), builds warning-free. `fast_route213`, normal mode,
300 s, `--catch-up 1`: `jsrf.exe`, `jsrf-native` and `jsrf-native --recording-budget 3 --recording-arena 8` all end with
`run-for elapsed`, no `ERROR` or `TRAP` lines, 60 fps in the intro and gameplay windows (the PC is vsync-bound).

Devkit (Console Size, rebooted first; production configuration: GLES2, `--gpu-vertices`, `shaders-o3f` cache with zero
misses), the fix against the frame-1329 probe written to `ux0:` (a 8.7 to 9.4 s `execute`), the route that killed three
diagnostic builds:

| run | result | newlib obtained / in use / free after the 1329 stall | arena allocations |
|---|---|---|---|
| fix, probe 1, 2, 3 | all three reach `run-for elapsed` | 54.6 MB / 40.1 MB / 14.5 MB (probe 2's stall line carries the same 54.6 MB peak) | 3, ever; largest frame 5,252 KiB, 585 draws; 0 over their reservation |
| scan-only diagnostic on the fix, 1 and 2 | both reach `run-for elapsed` | 57.2 MB / 42.7 MB / 14.5 MB | 3, ever |

The failed diagnostic builds had 62 MB obtained and 27 MB free at death. The heap's highest in-use value in the fix runs
is 54.4 MB of 54.6 MB obtained, at frame about 1,050 (a 2 s `execute`: shader work on the render thread, before the
probe), and it settled back to 40 MB; the 64 MiB budget leaves 12 MiB above that peak.

Frame rates (A-B-A-B-A-B, `--catch-up 1`, no probe, 180 s, rebooted first, control = the base commit built the same
way): median over the route's windows, control then fix, three runs each:

| window | control | fix |
|---|---|---|
| intro 121-1111 | 59.56, 59.63, 59.78 | 59.52, 59.88, 59.70 |
| heavy 1171-1441 | 9.93, 9.89, 9.88 | 9.94, 9.93, 9.94 |
| garage 1531-1621 | 25.50, 25.66, 25.46 | 25.50, 25.73, 25.65 |
| gameplay 1681-2941 | 34.96, 34.97, 34.97 | 34.98, 34.99, 34.99 |

So the fix costs nothing measurable.
