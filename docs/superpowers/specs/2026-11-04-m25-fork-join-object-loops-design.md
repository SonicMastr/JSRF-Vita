# M25: per-object loops on a second core (fork-join), exact by construction

Status: implemented on the PC 2026-11-04 (rulings at the end); the device A/B is pending. Evidence: spec M22 "Session s68-s72" and the s73-s78 sessions below. Scratch tools (not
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

## Rulings (implementation, 2026-11-04)

- **R1, D1 without a translator change.** The thread-private globals are reached only by decompiled code (the 41
  MMATRIX rows, the math library, `rng`; spec M19-D4's scan of the translation and M19's list for `0x00264BB4`), so no
  `TRANSLATION_FORMAT` change is needed: the split refuses to start unless every `matrix::`, `math::` and
  `collision::add_` row is the selected one (boot). The private block is the whole writable block of the two libraries,
  `0x00264B80`-`0x00264C13` (`game/src/split/split.h` lists it dword by dword): the geometry result, the saved angle
  table, `kResult` and the seven dwords after it, `rotate_axis`'s cosine, `look_at`'s scratch and the stack globals.
  `stack_global` takes a third tag (`xmem::kSplitWorkerTag` = 3) beside the overlap's; the math functions store
  through `split::module_store`, which on the worker writes its copy and sets the dword's bit in a 64-bit mask.
- **R2, the merge rule.** The worker's half is the later half in serial order, so the serial run's final value of
  anything both halves write is the worker's last write. The merge copies: the matrix cells from the shallowest to the
  deepest the worker reached (`load_identity` notes the cell it writes, `push`/`push_identity`/`pop` the cell they move
  to; a pushed cell is written whole, and a cell below the start is unchanged by the game half, so the worker's copy is
  the serial value either way), the current cell at the worker's depth, the scratch matrix if the worker built in it,
  each module dword whose bit is set, and each list's staged chain (its first item where the list's last link points,
  then the list's last link becomes the chain's). A worker that ran no task copies no cell. Unit tests run the same six
  tasks serially and split, with the worker shallower and deeper than the game half, and compare 704 KB of guest
  memory byte for byte (`tests/game/test_split.cpp`).
- **R3, D2 covers all seven appends.** `0x000AD7C0` appends to three lists, through `0x000162A0`, `0x00016320` and
  `0x00016240` (the last link at `+0x08` is `0x00016240`'s, not `add_entry`'s), so the six appends that were still
  translated are decompiled as rows (`collision::add_node_to_list_0..2`, `add_record_to_list_3`,
  `add_entry_to_list_5`, `add_entry_to_list_6`); on the worker each goes to a staged chain per list.
- **R4, which instances qualify (D3).** A split class is a table row: its update method and a predicate on the task's
  own fields. `0x000AD7C0`'s state at `+0xF4` selects its jump table's case (`0x000AD861`, table `0x000ADBB8`): states
  1, 2, 3, 5, and 4 while its counter `+0xF8` is below `0x258`, touch only the task, the D1/D2 state and the lists.
  State 0 calls `0x000AD2D0`, state 6 kills tasks through its parent's table (`0x000B4090` → `0x00011BE0`,
  `0x00011C20`), and state 4's counter passing `0x258` calls `0x000BA800` (an effect through virtual calls): those tasks
  end a run. A run is the consecutive siblings that qualify, have no children and are not killed; at least 6 (shorter
  runs stay serial; the walk is not offered their remaining tasks again), at most 256; first half `n / 2` on the game
  thread.
- **R5, the worker's identity and stack.** The worker is a host thread the kernel never sees (no impersonation: the
  game thread keeps running as itself). `adopt_thread_cpu` gives it a `thread_cpu()` (the guest-call service reads
  it), loaded at each fork with the game thread's registers, ESP on its own 128 KB guest stack below a copy of the game
  stack's top 0x100 bytes, and `fs:[0]` on its own TIB dword (a copy of the game thread's exception list). Its guest
  block (module copy, TIB, matrix block of 16 cells, stack) lies in the image area at the first 64 KB boundary after
  the XBE (`split_block_address`, committed by the boot), so no arena allocation moves and the guest layout is the one
  a run without the split has. At the join the game thread's registers become the worker's except ESP and the fs:
  bases; a register pointing into the worker's stack moves to the same place under the game thread's ESP; the x87
  sticky flags are both halves' union.
- **R6, the backstop.** On the worker these stop the run (`game::unreachable`, exit code 6, a line naming it):
  `run_adapter` (every kernel import and XDK replacement, Direct3D included), the guest service's XDK rows,
  `game::kernel`'s services (the heap's critical section, virtual memory), the task manager's mutators (construct,
  destroy, attach, append, kill, schedule, register, set_value), the random-number generator, saving, restoring,
  creating or destroying the matrix stack or the angle table, `look_at` (its rotation matrix `*0x0022E600` is shared),
  `transform_points` into the transform scratch `0x00231D40`, and an append to a world other than `0x0022FCE8`. The
  join also stops the run when a premise broke: the game half left the matrix stack at another depth, a half moved its
  ESP or left an exception frame open, or a task of the run changed its sibling link, gained children or was killed.
- **R7, deterministic mode.** The second half runs after the first on the game thread, with the worker's tag, on the
  worker's registers, guest stack and TIB dword (loaded into the game thread's `thread_cpu()` for the half and put back
  after), then the same merge. `integration_split_updates` compares `--split-updates on` with `off` on
  `fast_route213.txt` frame for frame.
- **R8, placement.** `host::ThreadRole::Split`: CPU2, at 96 with CPU3 in use (the timer/DPC thread is on CPU3 then) and
  at 120 without it (below the DPC thread's 112); unplaced on a desktop. `--split-updates on` cannot be combined with
  `--draw-thread overlap` (both take the matrix library's per-thread redirect).
- **R9, the PC numbers (2026-11-04).** `fast_route213.txt`, 60 virtual seconds, deterministic: 1,644 runs split,
  11,097 tasks (5,754 on the worker), 411 runs of the class shorter than 6 left serial; the hash log equals
  `--split-updates off`'s for all 3,599 frames, with the second half on the worker's guest stack. Runs are short:
  6.75 tasks on average, so the 29 instances a tick come in about four runs, each a fork and a join. The same route in
  normal mode with the real worker (90 s) split the same 1,644 runs, ran to its end, and the game thread waited
  994.8 ms in all at the joins (0.6 ms a join on the PC debug build, mostly the semaphore wake-up); the join's cost on
  the Cortex-A9 decides the pass rule. Every-call A/B of the seven appends over 90 s of the route: 104,719
  comparisons, no difference.
- **Not proven on the PC.** The race check of D4's second bullet (a census against the split path) is not built; the
  deterministic compare proves the merge and the private state, not the absence of races between the halves beside
  each other, which rests on the s78 census and the backstop. The device's frame-digest identity and the pass rule's
  timing are the main session's.

## R10: withdrawn from normal mode (2026-11-05)

On the devkit the title's buses flickered with `--split-updates on` (seen by the user; session s93's 40 consecutive
flyover probes: every frame differs from inline around the buses, while `--d3d-front thread` alone matches inline in
all 40). The buses are `0x000AD7C0` tasks. Every task of the class writes and then reads back fields `+0x20` and `+0x24`
of one shared render-library object (vtable `0x001E1798`, constructor `0x0015F190`, a reference count at `+0x4C`); in
the PC run it lies at `0x05D07790`. Run serially, in either order, each task reads its own write, so the deterministic
tests could not see it: the worker's half first (no divergence), the game's real current matrix or the 16 KB below its
ESP poisoned during the worker's half (none), an extra item on every collision list (none). With the worker truly
concurrent in a deterministic run, the hash log diverged at frame 1109 (tick 1250, the third split run) in the worker's
first task, every time; with the worker thread running after the game half, it did not. A translation built with load
and write tracking named the only bytes both halves wrote and read during that run: `0x05D077B0`-`0x05D077B7`.

The census of D2 sampled ticks 1413-1683, where these writes did not occur, so whether a class is safe rests on a sample
that can miss shared state. The split saved about 0.4 ms a frame (s86, s87). `--split-updates on` now needs
`--deterministic` (exit code 2 otherwise), where the halves run in order and the machinery stays tested; no class runs
concurrently.
