# M17-D23 frame-preparation stage: design, review, status (2026-10-17)

**Status: parked behind its own Task F0. Not in the spec, not built.**

The stage (frame N+1's validation, FVL proofs, key ids, the opaque certificate and uniform planning on another core
while the render thread submits frame N) was designed and then reviewed twice. Two of the reviews' points decide its
status:

- K2's second zero-copy series (`JSRF-s6b-zcv*`, after the design was written) moved fast_route213's gameplay to
  47.6-47.8 fps (GXM today 43.6-43.9, GLES2 about 40.0). In those runs the render thread's `keys and plans` grew by
  4.5 ms a frame without moving FPS, the render thread sat idle in fence waits for about 2.4 ms a frame, and the game
  waited for recording storage only about 0.2 ms a frame. Gameplay is not limited by the render thread, so the stage
  cannot win it.
- The garage figure the design relied on ("about 28 of 31.6 ms busy") came from a frame range that was mostly not the
  garage; the clean runs do not show the garage bound by the render thread either.

So F0 (a device measurement on the K1 + zero-copy build of whether any window's game thread waits on the render
thread, with render-thread idle time measured per window) decides whether any of this is built. Until then the work
that pays is removing render-thread work, not moving it: K1, K2's zero-copy, and M17-D12 lever 5.

If F0 says go, every **blocker** and **important** finding below must be fixed in the design before Task F2 starts.
Two of them are not about speed: the two-plan handoff can lose a frame and its recording, and a stage at LOW priority
shares a no-preemption queue with CRI's ADX server (audio), which deterministic gates cannot see.

## The design as written (before review)

Spec amendment and plan tasks, 2026-10-17. Design only: nothing in the repository changes until Task F2 lands Part 1 in
`docs/superpowers/specs/2026-10-17-m17-native-gxm-renderer-design.md` and Part 2 in
`docs/superpowers/plans/2026-10-17-m17-native-gxm-renderer.md`.

## The answer in brief

Yes, it is planned, as M17-D23. It gets built only when a measurement says it can win. Task F0 is that measurement. It
runs on the K1 build, and on K2's build if zero-copy has landed by then. F0 must show two things in garage or gameplay:
the render thread still limits the frame, and the cores have idle time to take the moved work. If F0 says no, the
numbers go into the spikes note and D23 stays in the spec as "measured, not built".

The stage is not a thread that only GXM uses. It is a split of every preparing backend into a stage half and a render
half:

- The stage half is a `FramePreparer`. It holds only planning state and makes no libgxm or GL call.
- A host object, `rhi::FramePrep`, runs the stage half either on its own thread or inline on the render thread. Both
  modes run the same code in the same order and get the same results.

GLES2 shares three of the stage's parts: validation, the FVL proof and the opaque-alpha certificate. If GLES2 keeps the
stage, the D17 GLES2 arm includes it, as D12's rule for driver-independent levers requires.

What the design rests on, with the sources read: the M17 spec (D2, D4, D5, D6, D14, D17, D20, D22); M16-D3a; the
threading note and the spikes note, including the bring-up section; `gxm-bringup.report.md` and `gxm-spike.report.md`
(S1, S8); K1 (`claude/wt-gxm-fastpath`, commits `f88a069` to `6faa656`); K2 (`gxm-s6`, its uncommitted M17-D5a text and
spikes section, its scratch patch and the `JSRF-s6*` run folders, tabulated with `gxm-s6.out/arms.py`); and the code
(`render_loop.*`, `frame_queue.cpp`, `frame_list.cpp`, `renderer_vita.cpp`, `draw_vita.cpp`, `program_cache_vita.h`,
`uniform_plan.h`, `pass_plan.h`, `program_keys.h`, `key_table.h`, `vertex_payload.*`, `vertex_bounds.cpp`,
`opaque_alpha.*`, `gles2_backend.cpp`, `programs.cpp`, `vertex_workers.*`, `frame_recorder.*`, `host_native/boot.cpp`,
SDL3's Vita thread code, VitaSDK's threadmgr headers).

Five facts found while reading change the design or K1:

1. **Neither of K1's copies prefetches.** `rhi::copy_run` and `VertexBoundsScan::copy_bounded` are 64-byte NEON loops
   with no PLD. Into uncached contiguous memory, S6 measured that kind of loop at 38.5 ms per 4.96 MiB heavy frame, and
   newlib's `memcpy` at 16.9 ms. On the device, K1's copy could therefore be slower than the bring-up's `memcpy`. With
   the stage the render thread does only a plain copy, and D23 makes that copy `memcpy` unless the devkit shows a
   PLD-equipped `copy_run` is faster.
2. **Neither scan the stage moves prefetches either.** `VertexBoundsScan` (the FVL proof) and `opaque_stage_vertices`
   (the certificate) read cached arenas without PLD. S6 measured 8.08 ms/MiB for that, against 2.24 ms/MiB with a PLD
   256 bytes ahead. D23 adds the PLD.
3. **A new thread starts with the Vita's FPSCR, not the render thread's.** Vita threads start at FPSCR 0x03000000,
   which flushes denormals and uses default NaNs. `native::prepare_float_environment` clears DN, FZ and RMode only on
   guest threads and in `install`. The certificate's arithmetic would then decide differently for denormal inputs. The
   stage therefore copies the render thread's float control.
4. **SDL3's Vita thread inherits its creator's priority and runs on any game CPU.** `sceKernelCreateThread` is called
   with priority 0 (the caller's priority) and affinity 0 (all CPUs). The kernel's scheduler is not time-sharing: an
   equal-priority thread never preempts a running one. So a stage at the render thread's priority could hold a core the
   game thread is waiting for.
5. **K2's game run lost gameplay.** With zero-copy, gameplay fell from 43.75 to 36.56 fps. The renderer's
   `keys and plans` scope rose from 6.3 to 10.4 ms a frame, because FVL and the certificate now read uncached arenas.
   The stage takes exactly that work off the render thread. The rest of K2's loss is K2's to explain (about 2.45 ms a
   frame of fence waits).

---

## Part 1: the spec amendment

### M17-D23: the frame-preparation stage

#### D23.1 Why, and when it is built

At the bring-up (spikes note, "Device bring-up"), the render thread took about 28 ms of the garage's 31.6 ms frame and
17.7 ms of gameplay's 22.9 ms frame.

Gameplay's 17.7 ms broke down as:

| Scope | ms a frame |
|---|---:|
| validation and texture commands | 1.6 |
| keys and plans | 6.4 |
| scenes and draws | 9.4 |
| present | 0.2 |

The diagnostic split, whose figures are upper bounds that include about 9 us per clock read:

| Part | ms a frame |
|---|---:|
| FVL lowering | 2.9 |
| certificate | 5.2 |
| other keys | 6.5 |
| program resolution | 2.7 |
| slot copies | 4.1 |
| uniform blocks | 1.1 |
| rest of the draw | 2.4 |

Most of that is CPU planning: the FVL proof, key derivation, the certificate, validation and uniform block building.
None of it needs libgxm, and all of it is portable and doctested. D23 runs it for frame N+1 while the render thread
submits frame N. Unlike deferred contexts (D2), this parallelizes our own cost and adds no command-list overhead.

The stage is built only after K1, which cuts per-draw key and resolution cost, has been measured on the device. If K2's
zero-copy arenas (M17-D5a) are adopted by then, the measurement is taken on that build too. F0 then decides go or
no-go (Part 2): the stage is built only when, in garage or gameplay, the render thread still limits the frame and the
three game CPUs have the idle time to absorb the moved work. Otherwise the numbers are recorded and D23 is not built.

#### D23.2 Roles and the path of a frame

```
game thread --push--> FrameQueue --pop (role holder)--> prepare(frame, plan) --> Ready slot
                                                                                      |
render thread <--take-------------------------------------------------------------------+
render thread: execute_prepared(frame, plan) --> release(plan); recycle or park (K2) the recording
```

- **`rhi::FramePreparer`** is the stage half of a backend. It holds only planning state, with no reference to a device,
  context, patcher, texture arena, slot ring or statistics object. The types enforce the split: a preparer is
  constructed from options alone. `prepare(frame, plan)` writes one `FramePlan` per frame. Frames are prepared in queue
  order, by one caller at a time.
- **`rhi::FramePlan`** is what `prepare` decided for one frame: the per-draw decisions, the pass plans, the uniform
  block bytes, an error string, the frame number and per-frame counters.
- **`rhi::FramePrep`** is the host object between the FrameQueue and the render loop. It owns exactly two plans and the
  stage thread, if there is one. It hands frames to the render thread in queue order, each with its plan.
- **The role.** Whoever holds the role pops the next frame from the FrameQueue and prepares it: the stage thread, or
  the render thread when it takes over (D23.7). The role is taken and returned under FramePrep's lock. At most one
  thread holds it, and a thread takes it only when a plan is free.
- **The render thread** takes the Ready frame if there is one. Otherwise, if no one holds the role, it takes the role
  and prepares the frame inline. Otherwise it waits for Ready, timed, as it waits for the queue today. It then runs
  `execute_prepared`, releases the plan, and recycles or parks the recording.

Execution order equals preparation order equals pop order. Ready holds at most one frame, and the render thread
prepares a frame only when Ready is empty and nobody holds the role, so every frame popped earlier has already been
taken.

#### D23.3 What moves and what stays

**GXM: `GxmPreparer::prepare(frame, plan)`** does the following, in this order:

1. **Validation.** `rhi::validate(frame)` with its full index scan, and the point-size check (`check_point_sizes`,
   M17-D1).
2. **Texture state.**
   - `KeyDeriver::apply_uploads(frame)`: every create, then every upload in command order. This includes each level's
     alpha scan into the shared `AlphaTable` (D20, D23.5).
   - The texture sizes `plan_passes` keeps.
3. **Per draw, in draw order:**
   1. `plan_geometry` (K1's `SplitList`) and the 64,000-index check `indices_within_limit`.
   2. For an undecided deferred NV2A draw, the FVL proof: `VertexBoundsScan(layout).bounded` over vertices
      `[0, size / stride)` of the draw's run, with a PLD 256 bytes ahead, then `resolve_lowering_proved` (M16-D3a, the
      same bytes and conditions as `resolve_deferred`).
   3. Keys: `KeyDeriver::derive_ids` (K1), with the certificate inside it.
   4. The inputs id: `nv2a_vertex_inputs` or `fixed_vertex_inputs`, memoised per (program, layout) as K1's emitter does
      today, and interned in the KeyTable.
   5. The blend bits of `effective_blend(call.pipeline)`.
   6. The `PairKey`.
   7. The sampler words of every sampled stage (`draw_sampler_words`, as the key was derived).
   8. The certificate bit.
   9. The uniform blocks (D23.3a).
4. **Pass plans.** `plan_passes(frame, history)` with the `SurfaceHistory` (M17-D4a): load/store, backgrounds, clear
   draws, first use. It also gives the scene count and whether the frame presents.
5. **Destroys.** `KeyDeriver::apply_destroys(frame)` and the history's destroys.

**GXM: what stays on the render thread.** Every libgxm call, and everything tied to scenes, serials or GPU memory:

- `TextureArena::validate_frame`, `retire`, create, upload (the Morton and block copies into CDRAM) and destroy;
- the render targets and `TargetView` generations;
- the scene serial arithmetic (`last_serial`), the slot ring and its waits;
- the vertex and index run copies into the slots, or binding runs in place under K2;
- writing the uniform blocks into the slot, and generated line indices;
- program resolution: `PairKey` to patched programs, the patcher, registration, the miss policy and the miss file;
- `prepare_texture`: `note_use` against `serials.next`, the control-word memo and `sceGxmTextureInit*`;
- the state shadow and `emit_delta`;
- the default-uniform planner (scenes and program changes, including the clears' and present's external programs);
- `sceGxmDraw`, scenes, clears, present, probes and `read_color_image`;
- statistics, the scope windows and the log.

The stage calls no libgxm function at all. That includes the pure-CPU ones such as `sceGxmTextureInit*`, because the
SDK does not say which libgxm calls are thread-safe and M17-D2 makes the render thread libgxm's only user.

**GLES2: `Gles2Preparer::prepare(frame, plan)`** runs only the shared parts, in the same order:

- `rhi::validate`;
- the `AlphaTable` uploads;
- per draw: the FVL decision for an undecided deferred NV2A draw (`resolve_lowering` with the PLD scan; GLES2's
  `Programs::vertex` then finds it decided), and the certificate bit (`certificate_holds`, D23.5);
- the `AlphaTable` destroys.

GLES2's `execute_prepared` skips `rhi::validate`, fails with `plan.error`, and uses the plan's certificate bit where
`gles2_backend.cpp` now calls `opaque_stage_material`, `textures_.opaque_alpha` and `opaque_stage_vertices`. Everything
GL stays where it is: textures, `lod_free_stages`, programs, uniforms, buffers.

GLES2's `TextureStore` and GXM's `TextureArena` stop scanning alpha on upload. The stage's `AlphaTable` is the only
alpha state (D20), so no second copy can disagree with it.

#### D23.3a Uniform blocks across the split

`UniformPlanner` is split in two:

- **`BlockPlanner` (stage)** keeps the NV2A reuse rule (generation, snapshot and lowering, M17-D6) and the
  fragment/fixed host copies with word compares. It also keeps the per-frame `restart_reuse`.
- **`DefaultPlanner` (render)** keeps `default_needs_reserve` and its scene and program state.

For each draw and block kind, the plan holds a block index into `plan.blocks`. A reusing draw gets the same index as
the draw that wrote the block. Each `BlockRef` holds `bytes`, `align`, `data_bytes`, and one of:

- an offset into `plan.block_bytes` (fragment and fixed blocks, copied there by the stage);
- a pointer to `VertexDrawData::constants()` (NV2A blocks, valid while the render thread holds the frame).

The render thread remembers, per kind, the last block index it wrote and that block's slot address and slot. A draw
whose index equals the remembered one, while the frame is still in that slot, binds the remembered address. Any other
draw reserves and copies. This keeps today's rule that a frame moving into a second slot writes its blocks again.
`GXM uniforms: reused <n> of <m>` counts what the render thread actually wrote and reused.

#### D23.4 The handoff

**FramePrep's state, under its lock.** Each of the two plans is in exactly one state:

| State | Who holds the plan |
|---|---|
| Free | nobody |
| Preparing | the role holder |
| Ready | the slot |
| Executing | the render thread |

Beside the plans: the slot's `FrameList` (one at most), the role flag, `stopping`, `failed`, and two condition
variables. `ready_cond` wakes the render thread; `free_cond` wakes the stage.

**The stage thread's loop.**

1. Wait on `free_cond` until a plan is Free and the role is free, or until `stopping` or `failed`.
2. Take the role and mark the plan Preparing.
3. Release the lock and call `queue.pop_wait(frame, kFrameWaitNs)`.
   - On a timeout: lock, mark the plan Free, release the role, notify both conditions and loop.
   - Otherwise: run `prepare(frame, plan)` without the lock. Then lock, put the frame and plan in Ready, release the
     role and notify `ready_cond`.
4. A plan whose `error` is set makes the stage set `failed` and stop taking frames: the run ends on that frame.

**`take(frame, plan, timeout)`, on the render thread.**

1. If Ready holds a frame, move it out, mark its plan Executing and return.
2. Otherwise, if the role is free (always so in Inline mode), take it and mark the Free plan Preparing. Then
   `pop_wait(frame, timeout)` without the lock. On a timeout, give everything back and return false. Otherwise prepare
   inline, mark the plan Executing, release the role, notify `free_cond` and return.
3. Otherwise wait on `ready_cond` for the rest of the timeout, then go back to step 1.

`release(plan)` marks the plan Free and notifies `free_cond`. The render thread calls it right after `execute_prepared`.
The plan's pointers into the frame (NV2A constants) are never used after release. The stage clears a plan's vectors when
it reuses it, but never dereferences the old pointers.

**The FrameQueue is unchanged.** Its lock is a leaf. It warms three fresh recordings, then waits for recycled ones.
Recordings are acquired only by the game thread, never from a DPC. The reservations (`rhi::FrameReservation`, 8 MiB and
1,024 draws a recording) stay fixed. `recycle_frame` is still called by the render thread, after execute. `pop_wait` is
now called by the role holder, which is the only consumer at any moment.

**Drops and absorbs** happen only to frames still in the FrameQueue, under its lock, before anyone pops them, exactly as
today (`FrameQueue::push`, `FrameList::absorb_resources` with the reservation's limits). A popped frame (being prepared,
Ready or executing) can be neither dropped nor absorbed into. A dropped frame's texture commands therefore reach the
preparer and the renderer in the same frame, the receiving one, and in the same order. Each frame is prepared exactly
once.

**Pipeline depth on the Vita** stays at three recordings, the game's, the stage's and the render thread's:

- render executes frame k;
- the stage prepares frame k+1, or k+1 is Ready;
- the game records frame k+2 and waits for storage only if it finishes before the render thread finishes k.

That is the same depth and the same game-side waits as today (render k, queued k+1, game k+2). On the desktop without a
recording budget, the Ready frame is one more buffered frame than today: up to capacity 2, plus Ready, plus executing.
That costs at most one frame of latency on a desktop host, and none on the Vita.

**Probes.** `keep()` still keeps probed frames from being dropped. The probe is still copied inside `execute_prepared`,
after the frame's last pass and before the present (M17-D16), on the render thread.

**Recording (`--record-frames`).** `RecordingBackend` forwards `preparer()` to the inner backend and wraps
`execute_prepared`: it records, then calls the inner `execute_prepared`. Its `decide_lowering` finds each draw already
decided by `prepare`, from the same bytes and with the same result. Recording still runs on the render thread with
`read_color_image`. `keep_frames_for_run` still bounds the recordings.

**Replay and direct callers.** `--replay-dir`, `apps/gxm_smoke`, the fixtures and the tests call `Backend::execute`. On
a preparing backend, `execute` prepares inline into a plan of the backend's own, then calls `execute_prepared`. It
refuses to run while a FramePrep is attached to the preparer ("frame prep: execute() called while the stage owns the
preparer"), so two preparers can never run at once.

**K2 parking.** The render loop keeps K2's rules (M17-D5a item 4):

- at the top of each turn, recycle every parked recording whose fence has passed;
- call `take` with a timeout of 0 while anything is parked, and `kFrameWaitNs` otherwise;
- when `take` returns nothing and a recording is parked, wait for the newest parked fence and recycle.

The fence wait happens on the render thread with neither lock held. It names the newest submitted serial, as M17-D2
rules. The stage never sees a fence, a serial or a notification.

**Stop.** At render-loop exit, `FramePrep::stop` sets `stopping`, wakes both conditions and joins the stage thread. The
stage notices within one `kFrameWaitNs` pop timeout. `stop` then recycles any frame left in the slot. Stop runs before
the loop's `FinalStatistics` reports, because the preparer belongs to the backend. A native Vita exit that terminates
the process ends the stage with it, as it ends every other thread.

**Errors.** A frame the stage refuses fails `execute_prepared` before any libgxm or GL call for that frame, with the
same message the renderer gives today: validation, point sizes, the 64,000 index, an inputs failure, or a full KeyTable.
Some errors (the inputs and the index limit) used to stop a frame part-way, after earlier draws were submitted. Now they
stop it before its first scene. The run ends with `LoopEnd::BackendFailed` either way.

#### D23.5 Thread safety

**Ownership.** Every object either has one owner at a time, handed over through a mutex, or is immutable once shared,
or is atomic.

| Object | Writer | Reader | Why it is race-free |
|---|---|---|---|
| A recording's `FrameList` (commands, draws, arena, owned texture bytes) | the game (recording); `absorb_resources` while queued | the role holder, then the render thread | Owned by one party per state. Each transfer goes through the queue's lock (push and pop) or FramePrep's lock (Ready and take). Nobody writes a popped frame; reset happens in `recycle_frame` after the render thread is done. |
| `VertexDrawData::lowering_` | the role holder (`resolve_lowering_proved`) | the render thread and the recorder, later | Atomic with release and acquire, decided once. Each `VertexDrawData` belongs to exactly one draw of one frame: xd3d8 creates one per draw (`create_deferred`), and absorbing moves draws without sharing them. |
| `VertexProgramSnapshot`, `VertexDrawData::constants()`, owned texture pixels | nobody after creation | all | Immutable; only `shared_ptr` reference counts change, and those are atomic. |
| Preparer state: `KeyDeriver` (texture descriptions, program memo, KeyTable index), `AlphaTable`, `SurfaceHistory`, `BlockPlanner`, inputs memo | the role holder only | the role holder only | The role is taken and released under FramePrep's lock, so successive holders are ordered by happens-before. One holder at a time, in pop order. |
| KeyTable values (vertex keys, fragment keys, vertex inputs) | the role holder (interning) | the render thread's `ProgramCache`, on a pair miss, for ids in a plan it holds | See "Published keys" below. |
| The two `FramePlan`s | Preparing: the role holder | Executing: the render thread | Each state has one owner; states change under FramePrep's lock. |
| Render state: `Device`, serials, `SlotRing`, `StateShadow`, `DefaultPlanner`, `ProgramCache` pairs and patched programs, `TextureArena` revisions and `note_use` serials, targets, control-word memo, `BackendStats`, `MissLog`, `ScopeWindows` | the render thread | the render thread | The preparer has no reference to any of them. |
| FrameQueue | game (`acquire`, `push`), role holder (`pop_wait`), render (`recycle_frame`) | (same) | Its own lock, unchanged. |
| Process-wide state | allocator (newlib's locks on the Vita), `rhi::arena_stats` (atomics, never touched by `prepare`) | | `prepare` never logs: notes travel in the plan and the render thread logs them. |

**Published keys.** K1's `IdMap` keeps its values in a `std::deque`. A `push_back` there can reallocate the deque's
map while another thread indexes it. D23 therefore splits it:

- a **stage-only index**: hash slots and hashes;
- an **append-only `KeyStore` of values**: a fixed array of 32 chunk pointers, each chunk holding 64 values, made when
  the store is constructed and never reallocated. The writer fills a value completely, and allocates its chunk if
  needed, before the id appears in any plan.

The render thread reads `vertex(id)`, `fragment(id)` and `inputs(id)` only for ids in a plan it took through
FramePrep's lock. The order is: the writer writes the value, then releases the lock at publication; the render thread
acquires the lock at `take`, then reads the value. Later appends write other chunks or other slots, never a slot the
reader can reach.

Capacity is 2,048 vertex keys, 2,048 fragment keys and 1,024 inputs. For comparison, the census found 56 distinct keys
over four routes; the XBE scan bounds the NV2A family at 124 programs × 2 lowerings × 2 primitive classes = 496. A full
store fails the frame, naming the table.

The `ProgramCache` loses `intern_inputs` and keeps its own `IdMap<PairKey>`, which only the render thread touches.

**The certificate's alpha levels and the order of texture commands.** The `AlphaTable` is changed only inside `prepare`:

- the frame's creates and uploads before its first draw is keyed;
- its destroys after its last draw.

This is the renderers' own order (M17-D4; the GLES2 backend). The role serializes `prepare` calls in pop order, and a
dropped frame's commands are already inside the receiving frame when it is popped. The sequence the stage applies,
uploads(N), draws(N), destroys(N), uploads(N+1), and so on, is therefore exactly the sequence the render thread applied
before D23, whenever `execute(N)` happens to run.

The render thread's `TextureArena` applies the same commands to its own state at `execute(N)`. The two states share
nothing, and neither reads the other.

**Float control.** `FramePrep` captures the creating (render) thread's float control and the stage thread applies it
before it does anything else:

- on ARM, FPSCR bits 25:22 (DN, FZ, RMode);
- on x86 and x64, MXCSR's rounding, FTZ, DAZ and mask bits, plus the x87 control word on 32-bit x86.

The certificate's `positive_w` arithmetic and its `VCMPE` (`opaque_alpha.cpp`) then decide exactly as on the render
thread, denormals included.

**Locks.** FramePrep's lock is a leaf, at the same level as the FrameQueue's:

- the two are never held together;
- neither is held across `prepare`, `execute_prepared`, `pop_wait` (which takes the queue's lock itself), a fence wait,
  libgxm, GL, guest code or kernel code;
- no DPC takes either.

AGENTS.md's rendering rules gain one line saying so.

**Liveness.** The game waits for storage only when all three recordings are out: one Ready or being prepared, one
executing, one parked, or one queued. The render thread can always make progress. It executes the Ready frame, prepares
one inline, or waits for a parked fence, which completes because only the render thread submits scenes. Every wait in
FramePrep is a condition wait with its lock released, or a timed `pop_wait`.

**What the tools check.**

- ThreadSanitizer, in a WSL clang build, checks the FramePrep stress test, the KeyStore reader and writer test, and the
  GXM preparer run on a real stage thread against a reader that resolves pairs (Task F9).
- The libgxm recording shim checks that every `sceGxm*` call is made on the thread that called `sceGxmInitialize`
  (Task F7).

#### D23.6 Determinism

- **No guest-visible effect.**
  - The stage reads only the FrameList, which holds copies: vertex and index bytes in the arena, owned constants and
    owned texture pixels. M16 already rules that no guest or UP pointer reaches the renderer.
  - It is not a guest thread: it never takes the run token, touches a kernel object, reads the virtual clock or calls
    guest code.
  - It adds no recording, so the game thread's waits for storage are bounded as before.
  - Guest hash logs are therefore unchanged by construction.
- **Same plans, same pixels.** A plan is a function of the frame sequence the FrameQueue delivers, computed by the same
  code in pop order. Thread mode, inline mode and the pre-D23 renderer therefore make the same decisions:
  - the same keys, so the same programs and the same bank misses (a deterministic run still fails on any miss, M17-D11);
  - the same FVL decisions;
  - the same certificate bits, so D15.4's certificate counts are equal;
  - the same uniform bytes, pass plans and geometry.
- **Probes.** Probed frames are still kept and probed inside `execute_prepared`.
- **Frame drops.** The FrameQueue's drops are decided as before:
  - On the Vita, with three recordings, a push never finds two frames queued while one is being prepared and one
    executes, so nothing is dropped. (Today a drop needs a narrow race on the Vita.)
  - On the desktop, drops still depend on render speed, as today. The probe tests already rely on `keep()`.
- **Checks.**
  - `GxmFramePlan::digest()` (FNV-1a over every decision, never an address) is logged every 100 frames as
    `frame prep: plan digest <frame> <hex>` under `--frame-prep-digest`, a developer option.
  - Thread and inline runs, and a pre-D23 run through `tools/gxm_plan_check` (F10), must log equal digests.
  - Deterministic hash logs and probes must be byte-identical between `--frame-prep thread`, `--frame-prep inline` and
    the pre-D23 build (F10 on the PC, F11 on the device).

#### D23.7 Cores, priority and the inline fallback

**The census today.** S1 counted 13 threads holding 3.25 MiB of stack:

- main (render) 512 KiB;
- two TLS-check threads, 128 KiB each;
- tick, timers/DPC, the XBE entry thread, 5 guest threads, and 2 xd3d8 vertex workers, 256 KiB each.

None is pinned. SDL creates each with its creator's priority and affinity 0, which means all game CPUs. On the Vita,
SDL's priority levels are LOW 191, NORMAL 160, HIGH 112 and TIME_CRITICAL 64. Guest threads raised to HIGH, and the
timer/DPC thread, run at 112, which is in the per-CPU individual-queue range 64-127 although they are unpinned. Under
gxm, libgxm's display-queue thread runs on CPU2 (`SCE_GXM_INITIALIZE_FLAG_DISPLAY_QUEUE_THREAD_AFFINITY_CPU_2`, D14) and
mostly waits in its callback. Under GLES2, vitaGL initializes libgxm with its own flags. The vertex workers exist only
after the first CPU-vertex draw (`program_threads()` is lazy), so a gxm run and a `gles2 --gpu-vertices` run never
create them; the Vita's default GLES2 (CPU vertices) does. Whether a CPU has free time is not known. F0 measures it.

**The stage thread.**

- Name `rhi frame prep`, with a 128 KiB stack.
- Created by the render thread after the renderer and before `hold_headroom`, so its stack counts against the D15.2
  headroom, and before any guest thread starts.
- Affinity: any game CPU (0).
- Priority: **LOW (191)**, set by the thread itself on entry. That is the common ready queue, below the game and render
  threads (160). Because the scheduler never lets an equal-priority thread preempt a running one, a stage at 160 could
  keep the game thread off a core. At 191 the stage runs only on time no game, render, audio or CRI thread wants, which
  is exactly the free core time it is meant to use.
- Its stack high-water mark is measured in F11 with S1's method (the kernel fills a new stack with 0xFFFFFFFF). 128 KiB
  is cut to 64 KiB if it uses less than 16 KiB.

**Fallbacks**, in three layers:

1. **Takeover.** When the render thread finds Ready empty and nobody holds the role, it prepares the next frame itself
   (D23.4). A stage that cannot get a core therefore costs nothing beyond inline mode: the render thread does the work
   it did before D23. A stage preempted in the middle of `prepare` does make the render thread wait. That is counted
   (`render waited`) and measured.
2. **`--frame-prep inline`** runs no stage thread at all: the same `prepare`, on the render thread.
3. **Defaults.** Thread mode becomes the default for a renderer only when F11's A-B-A-B shows it beats inline by more
   than the spread S in garage or gameplay and loses by no more than S in any window (heavy included). The pinned arm
   (CPU2 at priority 127, the lowest individual-queue priority, which the SDK pairs with a one-CPU mask) and a NORMAL
   priority arm become the default only under the same rule. Until then the default is `inline`, so the code path ships
   tested before its thread does.

#### D23.8 K1 and K2

| Part | Without K1 | With K1 | With K2 (zero-copy) | Without K2 (slot copies) |
|---|---|---|---|---|
| Keys in the plan as ids | Not built: carrying full `DrawKeys` (2 KB XVS words a draw) through the plan costs more than it saves | `DrawKeyIds`, `PairKey` and `blend_bits` from `key_table.h`; `derive_ids` moves from the emitter back into `prepare` | (same) | (same) |
| KeyTable storage | (n/a) | the KeyStore split (D23.5) replaces `IdMap`'s deque for the three tables the render thread reads | (same) | (same) |
| FVL proof | (n/a) | In `prepare`, a separate PLD scan of the draw's run. K1's fused `copy_bounded` path in `copy_vertices` sees `lowering_pending() == false` and takes the plain copy. It stays as the path for an undecided draw, and the shim asserts that no prepared frame reaches it (`proved at copy 0`) | The scan reads the uncached arena at 7.6 ms/MiB, on the stage | The scan reads the cached arena at 2.24 ms/MiB with PLD, on the stage; the render thread copies the run with `memcpy` (fact 1) |
| Certificate | moves | moves | Reads uncached memory, on the stage. This is where K2's +4.1 ms of `keys and plans` came from | Reads cached memory with PLD (fact 2) |
| Can the stage write frame N+1's slot? | No | No | No slot copies to move | No (below) |
| Recordings | 3 | 3 | 3, one of which may be parked. The stage holds one of the three while it prepares, so a parked recording competes with the game's. F11 counts the game's acquire waits; a fourth 8 MiB block does not fit Console Size's user RAM | 3 |

**The stage does not write slots.** Four reasons:

1. The slot ring has one writer, whose reservations and retirement follow scene serials only the render thread knows.
2. Retiring the slot frame N+1 needs means retiring frame N-2's scenes a frame earlier than today. Waiting for that
   would be a wait on an older serial, which `sceGxmNotificationWait` cannot do: it completes only on equality (D2),
   so the stage could only spin.
3. S6 showed it is the uncached writes themselves that load the bus (a pointer chase is +85% slower while CPU1 copies
   into the slots). Moving them to another core moves the contention, it does not remove it. K2 removes it.
4. It shortens the GPU's slack by one frame.

**Which parts depend on which.**

- The stage depends on K1's ids.
- It is independent of K2: with slot copies the render thread keeps its plain copy; with zero-copy it binds in place.
- Its value is higher with K2, where the stage absorbs the uncached reads that cost K2 its gameplay.
- K1's fused proof becomes a fallback path. K1's NEON `copy_run` should be checked on the device against `memcpy`
  either way (fact 1).

#### D23.9 Expected savings and their limits

**How the projections are made.**

- The bring-up's diagnostic split is corrected for its clock overhead, by scaling to the clean execute time
  (gameplay 26.4 ms diagnostic against 17.7 ms clean).
- K1's PC ratios are applied: resolve ×0.14, keys without the certificate ×0.3, certificate ×1.0.
- S6's per-MiB costs are applied to the copies and scans.

These are projections; F0 replaces them with K1's device scopes (`--gxm-scope-windows`, K1 commit `6faa656`) before any
D23 code is written. Times are ms a frame.

| | heavy 1171-1441 | garage 1531-1621 | gameplay 1681-2941 |
|---|---|---|---|
| Frame, gxm at the bring-up | 105 (9.55 fps) | 31.6 | 22.9 (43.7 fps) |
| Render thread, bring-up | about 75 (estimated) | about 28 | 17.7 (measured) |
| Render, after K1 (projected) | 40-55 | 17-21 | 11-13.5 |
| Moved to the stage | 10-15: validation with index scans 2-4, certificate 3-4, keys and ids 2-4, the FVL proof's share of the fused copy, block building, sampler words | 8-10 | 6.2-7.7: validation 1.0-1.4, certificate 3.5-3.9, keys, inputs and pair ids 1.3-1.6, FVL share 0.1-0.3, blocks 0.2-0.4, words 0.1 |
| Render after K1 + D23, slot copies | 30-45 | 9-12 | 4.5-6.5 |
| Render after K1 + K2 + D23 | 10-25 | 3-6 | 2-4 |
| Stage's own time, slot copies (includes the separate FVL scan: heavy 1.09 MB → 2.4 ms, gameplay 0.18 MB → 0.4 ms) | 12-17 | 9-11 | 6.6-8.1 |
| Stage's own time with K2 (uncached reads at 7.6 ms/MiB) | 20-30 | 11-14 | 9-12 |
| Expected FPS effect | None: the game thread limits this window. The gate is no loss beyond S | Up to the next limiter (game thread or GPU), unmeasured | Up to the next limiter. Today the render thread is idle 5.2 ms of 22.9, so something else already limits gameplay at or near 22.9 ms |
| Intro 121-1111 | vblank-capped; no change | | |

**The limits.**

1. A frame is as slow as its slowest limiter: game thread, render thread, stage or GPU. D23 shortens only the render
   thread. Gameplay's render thread is 77% busy at the bring-up, so after K1 its limiter is probably the game thread or
   the GPU, and D23 may add nothing there. The garage (89% busy) is where D23 is most likely to show. F0's game
   acquire-wait and render pop-wait times say which thread limits each window.
2. Heavy is bound by the game thread. Its loss against GLES2 comes from the bus (K2's territory), not from render-thread
   CPU. D23 cannot help it, and could hurt it if the stage took the game thread's core: hence LOW priority, and the
   gate's no-loss rule.
3. Inline mode costs a little more than K1's fused path: the separate FVL scan, about 0.4 ms in gameplay and 2.4 ms in
   heavy. That is why inline is the fallback and not the goal. Heavy's render thread has about 30 ms of slack.
4. The render floor stays: the copies (unless K2), the libgxm calls (S8: about 6-10 us a draw), uniform block writes,
   texture uploads, program resolution and present.
5. Memory: about 0.95 MiB more user RAM (D23.10).
6. The D17 bar may rise. GLES2's certificate cost 7.6 ms a frame instrumented, so if GLES2 keeps the stage (F11),
   GLES2's arm gets faster too. GXM keeps its per-draw advantage (S8: GLES2's floor is about 45 us a draw).

#### D23.10 Memory

Two plans are allocated in `FramePrep`'s constructor on the render thread, before guest threads start, and never
regrown during normal frames:

- draw plans: 1,024 entries (`kRecordingDraws`) of about 112 bytes;
- block refs: 2 × 1,024 × 16 bytes;
- block bytes: 256 KiB (the census's reuse rates leave a heavy frame about 70 KiB of written fragment and fixed blocks;
  every draw missing would need 960 KiB);
- pass vectors.

That is about 420 KiB a plan, 0.82 MiB of heap in all. A frame beyond 1,024 draws or 256 KiB of blocks grows its plan
and is counted ("plans over reservation"), as a recording over its reservation is.

KeyStore chunks are made on demand, at most 32 × 64 values a table, and are worth tens of KiB at the census's key
counts. The stage's stack is 128 KiB. The memo for inputs moves rather than grows.

D15.2's Console Size headroom run (n = 3,670,016 bytes) is repeated with the stage on. The heap's peak is reported
against the 64 MiB heap, or K2's 40 MiB, beside the bring-up's 59.9 MB.

#### D23.11 Options, statistics and scopes

| Option | Field | Rule | Default |
|---|---|---|---|
| `--frame-prep inline\|thread` | host `frame_prep` | Any renderer. A renderer without a preparer (sdlgpu, null, census, identities) ignores it and logs `frame prep: none (the <name> renderer prepares nothing)` | `inline` until F11 decides, per renderer (D23.7) |
| `--frame-prep-core any\|0\|1\|2` | host `frame_prep_core` | Vita builds only; elsewhere a bad command line (exit code 2, "--frame-prep-core is PS Vita only"). With a core, the stage is created on that CPU at priority 127 | `any` |
| `--frame-prep-digest` | host `frame_prep_digest` | Developer option: logs the plan digest every 100 frames | off |
| `--thread-census <first>-<last>[,...]` | host `thread_census` | Vita builds only; elsewhere exit code 2. F0's per-thread and per-CPU census, one line per window and thread at exit | off |

The statistics, every 600 frames and at exit, from the render thread:

```
frame prep: <inline|thread>, <n> frames (stage <a>, inline <b>), render waited <c> times for <ms> ms,
stage waited <ms> ms for a plan, prepare <us> us a frame, plans over reservation <n>
```

The plan carries `prepare_us`, the time `prepare` took, read by two clock reads a frame. The render thread adds it to a
`prepare` scope, and to K1's `ScopeWindows` for the frame it executes, so `GXM time window <a>-<b> prepare: <us> us over
<n> frames` sits beside the render scopes. The render scope `keys and plans` disappears (README's scope table changes
with it). Counters made in `prepare` travel in the plan and are added by the render thread: certified draws, FVL
bounded and strict decisions, blocks written and reused per kind, inputs memo misses. The stage keeps no shared counter.

#### D23.12 Gates

1. **Desktop doctests** on both presets:
   - FramePrep: order, ownership, timeouts, takeover, stop, errors, drops and absorbs through a real FrameQueue, and
     float control;
   - KeyStore;
   - the uniform planner split;
   - `AlphaTable` and `certificate_holds`;
   - `GxmPreparer` and `Gles2Preparer` equal the per-draw reference over random frames;
   - the render loop with a fake preparing backend, including K2's parking order.
2. **ThreadSanitizer** in WSL with clang (`scripts/tsan_check.sh`, `-fsanitize=thread`): the threaded stress tests
   report nothing. MSVC has no TSan, so the PC presets run the same tests without it.
3. **The libgxm recording shim**:
   - no `sceGxm*` call from any thread but the one that called `sceGxmInitialize`, while a std::thread prepares frame
     N+1 during frame N's execute;
   - `proved at copy 0`;
   - every existing shim test passes, with plans made by the preparer.
4. **PC game level** (F10):
   - deterministic GLES2 runs of `fast_route213.txt` and `none.txt` with `--frame-prep thread`, `inline` and the
     pre-D23 build give byte-identical hash logs, probe images and certificate counts;
   - `tools/gxm_plan_check` over GLES2 recordings gives equal GXM plan digests in thread mode, in inline mode and
     against the reference.
5. **Device** (F11):
   - D15.4's deterministic routes with `--frame-prep thread`: hash logs identical to GLES2, zero bank misses, equal
     certificate counts, equal plan digests in thread and inline mode;
   - D15.2's headroom with the stage;
   - then A-B-A-B timing: reboot, Console Size, `--catch-up 1`, no probes, at least three runs an arm, D17's windows and
     spread.
6. **The default.** GXM becomes the Vita's default only through D17, on the build that would ship, with D23 at
   whichever default F11 chose for each renderer.

### Amendments to other decisions

- **M17-D2.** Add: "The render thread remains libgxm's only user. The frame-preparation stage (D23) calls no libgxm
  function, waits on no notification and holds no serial."
- **M17-D4.** The order of `execute(frame)`:
  - `rhi::validate`, the point-size check and key derivation move to `prepare` (D23.3);
  - `execute_prepared` begins with the arena's frame-level texture checks.

  The render-thread budget excludes `prepare`, which is reported on its own `prepare` scope. The scope list loses
  `keys and plans`.
- **M17-D6.** `UniformPlanner` becomes `BlockPlanner` (stage) and `DefaultPlanner` (render), with the block-index rule
  of D23.3a.
- **M17-D14.** Add the stage thread: LOW priority, any CPU, 128 KiB stack. Its pinned and NORMAL arms are measured with
  D14's rule.
- **M17-D17.** The arms carry `--frame-prep` at the default F11 chose for each renderer. The reported numbers gain
  `prepare` and the `frame prep:` line.
- **M17-D19.** MH3's pipelined game draw (overlapping the game's update) is still out of scope. D23 overlaps only
  renderer-internal work.
- **M17-D20.** Add: "Both renderers run the certificate in `prepare` through `rhi::detail::certificate_holds` over one
  `rhi::detail::AlphaTable`. The renderers' texture stores no longer keep alpha."
- **M17-D22.** D23.11's options and lines.
- **AGENTS.md** (rendering rules):

  > The frame-preparation stage (spec M17-D23) plans frames off the render thread. Its lock is a leaf, like the
  > FrameQueue's, and is never held with it or across prepare, execute, libgxm, GL, guest or kernel code. `prepare`
  > makes no libgxm or GL call, logs nothing and reads no guest memory. Its state is touched only by the role holder,
  > in queue order.

- **Order of work.** D23 follows K1's device measurement and K2's decision, and precedes the D12 levers. A D12 lever
  that is planning (lever 4's per-surface certificate) goes in `prepare`.

---

## Part 2: plan tasks

The repository's plan style: test first, each task in its own scratch worktree, both presets warning-free, README in the
same task as each option (AGENTS rule 6), `Co-Authored-By:` naming the model, never `git add -A`. Device tasks follow
`notes/2026-10-17-vita-devkit-measurement.md`. F0 gates the rest.

### Task F0: per-core load census on the K1 build (extends Task S10; device; go/no-go)

**Files:**
- Create: `host_common/thread_census.{h,cpp}` (portable aggregation), `host_native/vita/thread_census_vita.cpp`
- Modify: `libs/xplat/src/vita/` (a registry of the UIDs of threads xplat creates), `libs/rhi/src/frame_queue.cpp` and
  `rhi.h` (`FrameQueue::wait_stats()`: the producer's acquire waits, count and ns, as atomics),
  `host_common/render_loop.cpp` (pop-wait ns), `host_common/cli.{h,cpp}`, `README.md`
- Test: `tests/host_common/test_thread_census.cpp`, `tests/rhi/test_frame_queue.cpp`, `tests/host_common/test_cli*.cpp`

**Interfaces:**
- Produces: `struct ThreadSample { std::string name; uint64_t run_us; int32_t last_cpu; int32_t cpu_changes;
  int32_t priority; int32_t affinity; }`, `struct CpuSample { uint64_t idle_us; uint32_t switches; }` and
  `class CensusWindows`. It sums the deltas between a window's first and last frame and prints
  `thread census <a>-<b> <name>: <ms> ms a frame on cpu <c>, <n> cpu changes, priority <p>` and
  `thread census <a>-<b> cpu<i>: idle <ms> ms a frame, <n> switches`, plus
  `thread census <a>-<b> waits: game acquire <ms>, render pop <ms> ms a frame`.

**Steps:**
- [ ] **Step 1:** Write doctests:
  - `CensusWindows` over synthetic samples: deltas, frames counted as the render loop's fps lines count them, windows
    that do not overlap;
  - `FrameQueue::wait_stats` counts a producer that waits for recycled storage;
  - CLI: `--thread-census` parsing; refused on PC builds (exit 2, "--thread-census is PS Vita only").

  Run; expect FAIL (compile). Implement the portable parts. Run both presets; expect PASS.
- [ ] **Step 2:** Implement the Vita part. At the first and last frame of each window, on the render thread from the
  `frame_presented` hook, read:
  - `sceKernelGetSystemInfo` for each CPU's `idleClock`, `comesOutOfIdleCount` and `threadSwitchCount`;
  - `sceKernelGetThreadInfo` for each registered thread's `runClocks`, `lastExecutedCpuId`, `changeCpuCount`,
    `currentPriority` and `currentCpuAffinityMask`.

  All are declared in VitaSDK's `psp2/kernel/threadmgr/thread.h`. Threads we did not create (libgxm's display thread,
  SDL audio, system threads) show as the difference between busy time and our threads' run time.
- [ ] **Step 3 (scratch, not merged):** Port the bring-up's diagnostic split (`gxm-bringup.out/diag/`) onto K1, with a
  calibration loop at start (10,000 clock reads) whose per-read cost is subtracted. It gives, per window, the time of
  everything D23 would move: `rhi::validate`, point sizes, the FVL decision, `derive_ids` with the certificate, the
  inputs and pair ids, block building and sampler words.
- [ ] **Step 4 (device):**
  - Reboot, Console Size, `--catch-up 1`, no probes, fast_route213 for 180 s.
  - Run the census with the four windows on three builds: K1's gxm build with `--gxm-scope-windows`, GLES2 (the D17
    arm), and the K2 build if K2 is adopted.
  - Run them interleaved, three runs of each.
  - Then one run of each with the Step 3 diagnostic.
- [ ] **Step 5:** Decide go or no-go.
  - **GO** when, for gxm in garage or gameplay, all three hold:
    - (a) the game's acquire waits are at least 1 ms a frame (the game waits for the render thread);
    - (b) the render thread is busy at least 85% of the frame;
    - (c) the three CPUs' summed idle time is at least 1.5 × the movable work Step 3 measured.
  - **NO-GO** otherwise. Write the numbers, the windows that failed, and the stage's status ("measured, not built") in
    `notes/2026-10-17-m17-gxm-spikes.md`, section "Frame preparation (D23): census". Stop here.
  - On GO, record the same section and continue.
- [ ] **Step 6:** Commit the census, the README rows and the note.

### Task F1: float control and pinned, prioritized threads

**Files:**
- Create: `libs/rhi/src/float_control.{h,cpp}`, `libs/xplat/src/vita/thread_pinned.cpp`
- Modify: `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/sdl/thread.cpp`, `libs/xplat/CMakeLists.txt`
- Test: `tests/rhi/test_float_control.cpp`, `tests/xplat/test_thread_options.cpp`

**Interfaces:**
- Produces:
  - `struct rhi::detail::FloatControl`, with `FloatControl capture_float_control()` and
    `void apply_float_control(const FloatControl&)`. ARM: FPSCR bits 25:22. x86 and x64: MXCSR bits 6 and 7-15, plus
    the x87 control word on 32-bit x86. Status flags are never copied.
  - `xplat_thread* xplat_thread_create_on(xplat_thread_fn fn, void* arg, size_t stack, const char* name, int cpu,
    xplat_priority priority)`. `cpu` is -1 for any CPU. On the Vita, `cpu` 0-2 creates the thread with
    `sceKernelCreateThread`'s mask `SCE_KERNEL_CPU_MASK_USER_0 << cpu` (0x00010000, 0x00020000, 0x00040000, VitaSDK
    `psp2/kernel/cpu.h`); join is `sceKernelWaitThreadEnd` then `sceKernelDeleteThread`. Desktop builds refuse
    `cpu >= 0` and return null with `xplat_last_error()`. `priority` is applied by the new thread before it runs `fn`.

**Steps:**
- [ ] **Step 1:** Write the tests and watch them fail:
  - a thread started by a helper that applies a captured control reports the creator's control, after the creator set a
    non-default rounding mode (and FTZ where available), restored at the end;
  - status flags are not copied;
  - `xplat_thread_create_on(..., -1, XPLAT_PRIORITY_LOW)` runs and joins;
  - `cpu = 0` is refused on the desktop.
- [ ] **Step 2:** Implement. On the Vita, the pinned path is compiled by `scripts/vita_build.sh` and checked on the
  device in F11. Run both presets and the Vita build (warning-free).
- [ ] **Step 3:** Commit.

### Task F2: the FramePrep core and the Backend interface

**Files:**
- Create: `libs/rhi/include/rhi/frame_prep.h`, `libs/rhi/src/frame_prep.cpp`
- Modify: `libs/rhi/include/rhi/rhi.h`, `libs/rhi/CMakeLists.txt`,
  `docs/superpowers/specs/2026-10-17-m17-native-gxm-renderer-design.md` (Part 1 above),
  `docs/superpowers/plans/2026-10-17-m17-native-gxm-renderer.md` (Part 2)
- Test: `tests/rhi/test_frame_prep.cpp`

**Interfaces:**
- Produces:

```cpp
namespace rhi {
class FramePlan {
public:
    virtual ~FramePlan() = default;
    uint64_t frame_number = 0;   // the frame prepare() saw; execute_prepared fails on any other
    std::string error;           // non-empty: the frame cannot run; execute_prepared fails with it
    uint64_t prepare_us = 0;     // prepare()'s own time, for the scopes (M17-D23 §11)
};
class FramePreparer {            // the stage half of a backend: planning state only, no device (M17-D23 §2)
public:
    virtual ~FramePreparer() = default;
    virtual std::unique_ptr<FramePlan> create_plan() = 0;              // twice, render thread, before guest threads
    virtual void prepare(const FrameList& frame, FramePlan& plan) = 0;  // queue order, one caller at a time
};
enum class FramePrepMode : uint8_t { Inline, Thread };
struct FramePrepConfig {
    FramePrepMode mode = FramePrepMode::Inline;
    int cpu = -1;                                   // Thread: -1 any game CPU; 0-2 pinned (Vita), priority 127
    size_t stack_bytes = size_t(128) << 10;
};
struct FramePrepStats {
    uint64_t by_stage = 0, by_render = 0, render_waits = 0, render_wait_ns = 0, plan_wait_ns = 0;
};
class FramePrep {
public:
    FramePrep(FrameQueue& queue, FramePreparer& preparer, const FramePrepConfig& config);
    ~FramePrep();                                    // stop()
    bool start(std::string& err);                    // Thread: creates the stage with this thread's float control
    bool take(FrameList& frame, FramePlan*& plan, uint64_t timeout_ns);   // render thread
    void release(FramePlan* plan);                   // render thread, right after execute_prepared
    void stop();                                     // render thread: joins, recycles a frame left in Ready
    FramePrepStats stats() const;
};
// Backend gains (rhi.h):
//   virtual FramePreparer* preparer() { return nullptr; }
//   virtual bool execute_prepared(const FrameList&, const FramePlan&, std::string& err);   // default: execute()
// A preparing backend's execute() prepares inline into a plan of its own, then calls execute_prepared(). It refuses
// while a FramePrep is attached ("frame prep: execute() called while the stage owns the preparer").
}
```

**Steps:**
- [ ] **Step 1:** Write the doctests. They use a fake preparer that records which thread prepared each frame and its
  order, and writes the frame number and a running counter into the plan. They use a real `FrameQueue` with three fresh
  recordings and a reservation.
  - "frames come out in push order, each with the plan prepared for it", in both modes;
  - "at most one frame is Ready and one Executing; the third recording stays with the producer";
  - "the render thread prepares inline when the stage holds no frame and Ready is empty" (the stage is stalled by a test
    gate);
  - "a frame dropped while queued has its texture commands prepared in the receiving frame";
  - "a failed plan fails exactly its frame and stops the stage";
  - "stop() joins and recycles the Ready frame";
  - "take() with timeout 0 returns at once when nothing is Ready and the role is held";
  - "the stage thread's float control equals the creator's";
  - "execute() refuses while a FramePrep is attached".

  Run; expect FAIL (compile).
- [ ] **Step 2:** Implement D23.4 exactly: two plans, the role, the two conditions, the lock released around `pop_wait`
  and `prepare`, the sticky `failed`. The stage thread sets `XPLAT_PRIORITY_LOW` and the captured float control first.
- [ ] **Step 3:** Add `TEST_CASE("frame prep stress")`. It runs 20,000 frames:
  - a producer at random speeds with `keep()` frames;
  - a stage whose `prepare` sleeps 0-200 us at random;
  - a render side whose execute sleeps 0-300 us and checks every plan's frame number and counter;
  - random render stalls that force drops and takeovers.

  It checks FIFO order, that every non-dropped frame is executed once, and that the final state equals an inline run of
  the same sequence (drop pattern recorded and replayed).
- [ ] **Step 4:** Run both presets; expect PASS, warning-free. Land Part 1 in the spec and Part 2 in the plan. Commit.

### Task F3: the render loop, the options and the hosts

**Files:**
- Modify: `host_common/render_loop.{h,cpp}`, `host_common/cli.{h,cpp}`, `host_common/frame_recorder.cpp`
  (`RecordingBackend`: forward `preparer()`, wrap `execute_prepared`), `host_native/boot.cpp`, `host/boot.cpp`,
  `README.md`
- Test: `tests/host_common/test_render_loop.cpp`, `tests/host_common/test_cli*.cpp`,
  `tests/host_common/test_frame_recorder.cpp`

**Interfaces:**
- Consumes: F2.
- Produces: `run_render_loop(rhi::Backend&, rhi::FrameQueue&, rhi::FramePrep* prep, const RenderLoopHooks&,
  uint64_t deadline_ns)`. `prep` is null when the backend has no preparer. The host builds the FramePrep after the
  backend and recorder wrap, before `hold_headroom` and the guest threads.

**Steps:**
- [ ] **Step 1:** Tests:
  - the loop with a fake preparing backend executes every frame with its plan;
  - `release` runs before `frame_executed`, and the frame is still held there;
  - the loop stops the FramePrep before `report_statistics`;
  - with K2's fence hooks present: the parking order of D23.4, a fence wait only when nothing is Ready, never while
    holding the role;
  - the recorder records before the inner `execute_prepared`, and a deferred draw is recorded with the lowering
    `prepare` chose;
  - CLI: `--frame-prep`, `--frame-prep-core` (Vita only, exit 2 elsewhere), `--frame-prep-digest`;
  - `frame prep: none (...)` for null and sdlgpu.

  Expect FAIL.
- [ ] **Step 2:** Implement. The `frame prep:` line every 600 frames and at exit. README: the options and the line.
- [ ] **Step 3:** Run both presets; run `integration_render` and `integration_lockstep` with `--frame-prep inline` and
  `thread` on the GLES2 and SDL GPU hosts that run them. Commit.

### Task F4: the KeyStore, published keys and the ProgramCache's reader view

**Files:**
- Modify: `libs/rhi/src/gxm/m17/key_table.{h,cpp}`, `libs/rhi/src/gxm/m17/program_keys.{h,cpp}`,
  `libs/rhi/src/gxm/m17/vita/program_cache_vita.{h,cpp}`, `libs/rhi/src/gxm/m17/vertex_inputs.h`
- Test: `tests/rhi/test_gxm_key_table.cpp`, `tests/rhi/test_gxm_key_store.cpp`, shim
  `tests/cmake/vita_gxm/test_draws*.cpp`

**Interfaces:**
- Produces:
  - `template <class V, size_t kChunk = 64, size_t kChunks = 32> class KeyStore`, with `KeyId append(const V&)` (the
    writer; returns 0 when full), `const V& at(KeyId) const` and `size_t capacity() const`.
  - `IdMap<V>` keeps its hash index and stores its values in a KeyStore.
  - `KeyTable` gains `KeyId intern(const VertexInputs&)` and `const VertexInputs& inputs(KeyId) const`.
  - `ProgramCache` takes a `const KeyTable&` and loses `intern_inputs`.

**Steps:**
- [ ] **Step 1:** Tests:
  - a value's address is stable across 2,000 appends;
  - `append` at capacity returns 0 and changes nothing;
  - K1's 240-random-frame equality (`table().keys(derive_ids) == derive`) still holds;
  - a threaded test, under TSan in F9: a writer interns random keys and hands ids to a reader through a mutex-protected
    queue, and the reader reads every value it was handed while the writer keeps appending; the values compare equal to
    a copy made at intern time.
- [ ] **Step 2:** Implement. ProgramCache reads keys only on a pair miss. Run the shim (131 of 131 plus the new tests),
  both presets. Commit.

### Task F5: shared certificate state, prefetching scans, the planner split

**Files:**
- Modify: `libs/rhi/src/opaque_alpha.{h,cpp}` (`AlphaTable`, `certificate_holds`, PLD), `libs/rhi/src/vertex_bounds.cpp`
  (PLD in `bounded`), `libs/rhi/src/gxm/m17/program_keys.{h,cpp}` (KeyDeriver uses `AlphaTable`),
  `libs/rhi/src/gxm/m17/uniform_plan.{h,cpp}` (`BlockPlanner`, `DefaultPlanner`),
  `libs/rhi/src/gles2/texture_store.{h,cpp}` and `libs/rhi/src/gxm/m17/texture_arena.{h,cpp}` (alpha removed after
  F7/F8 switch over)
- Test: `tests/rhi/test_opaque_alpha.cpp`, `tests/rhi/test_vertex_bounds.cpp`, `tests/rhi/test_gxm_uniform_plan.cpp`,
  `tests/rhi/test_gxm_program_keys.cpp`

**Interfaces:**
- Produces:
  - `class rhi::detail::AlphaTable` with `apply_uploads(const FrameList&)`, `apply_destroys(const FrameList&)`,
    `apply_create`, `apply_update`, `apply_destroy` and `bool opaque(TextureId) const` (id 0 holds; unknown ids and
    targets never do, pinned to today's GLES2 `TextureStore::opaque_alpha` and GXM `TextureArena::opaque_alpha` by a
    test).
  - `bool rhi::detail::certificate_holds(const FrameList&, const DrawCall&, const AlphaTable&)`: material, both
    textures, vertices, no PointSize attribute.
  - `BlockPlanner` (`nv2a_constants`, `fragment_block`, `fixed_block`, `restart_reuse`, block stats) and
    `DefaultPlanner` (`default_needs_reserve`, default stats).

**Steps:**
- [ ] **Step 1:** Tests:
  - `certificate_holds` equals the GLES2 draw path's `opaque` expression over random draws (point-size and NV2A draws
    included);
  - `AlphaTable` in renderer order (create, upload, draw, destroy; a replacement upload revokes);
  - the PLD versions give the same verdicts as the current loops over K1's property sets (random layouts, injected
    NaN/Inf/±2^24/-0/subnormal);
  - `BlockPlanner` and `DefaultPlanner` together make the same blocks, reuse decisions and reservations as
    `UniformPlanner` over the bench's synthetic heavy frame.

  Expect FAIL.
- [ ] **Step 2:** Implement. The PLD is `__builtin_prefetch(p + 256)` once per 64 bytes, under the same guard as the
  NEON paths. Run both presets and K1's `qemu-arm -cpu cortex-a9` harness for the NEON loops. Commit.

### Task F6: the GXM preparer and plan (portable)

**Files:**
- Create: `libs/rhi/src/gxm/m17/frame_plan.{h,cpp}`
- Modify: `libs/rhi/CMakeLists.txt`, `tools/gxm_draw_bench/gxm_draw_bench.cpp` (a third arm: `prepare` timed on its own,
  then the render-side steps)
- Test: `tests/rhi/test_gxm_frame_plan.cpp`

**Interfaces:**
- Consumes: F2, F4, F5, K1's `derive_ids`, `plan_geometry`, `plan_passes`, `draw_sampler_words`.
- Produces:

```cpp
namespace rhi::gxm::m17 {
constexpr uint32_t kNoBlock = UINT32_MAX;
struct BlockRef { uint32_t offset = 0; const uint8_t* external = nullptr; uint32_t data_bytes = 0, bytes = 0;
                  uint16_t align = 64; };   // external: NV2A constants; otherwise block_bytes + offset
struct DrawPlan {
    PairKey pair;                    // DrawKeyIds, inputs id, blend bits
    GeometryPlan geometry;           // splits, index source, generated and arena index bytes
    uint32_t vertex_bytes = 0;       // the run the draw reads (first + count for a non-indexed draw)
    uint32_t vertex_block = kNoBlock, fragment_block = kNoBlock;
    SamplerWords words[4];           // per sampled stage, as the key was derived
    bool certified = false;          // M17-D20
};
struct PrepCounters { uint64_t certified, bounded, strict, inputs_misses, blocks_written[3], blocks_reused[3],
                      over_reservation; };
struct GxmFramePlan final : rhi::FramePlan {
    std::vector<DrawPlan> draws;     // index-aligned with frame.draws()
    std::vector<PassPlan> passes;
    uint32_t scene_count = 0;
    bool presents = false;
    std::vector<BlockRef> blocks;
    std::vector<uint8_t> block_bytes;   // 64-aligned
    PrepCounters counters;
    uint64_t digest(const KeyTable& keys) const;   // FNV-1a over every decision; keys by canonical hash, no address
};
struct GxmPrepOptions { bool compat = false; /* the key-changing D12 lever states, as they land */ };
class GxmPreparer final : public rhi::FramePreparer {
public:
    explicit GxmPreparer(const GxmPrepOptions& options);
    std::unique_ptr<rhi::FramePlan> create_plan() override;   // reserves D23.10's sizes
    void prepare(const rhi::FrameList& frame, rhi::FramePlan& plan) override;
    const KeyTable& keys() const;   // what ProgramCache reads (published ids only)
};
}
```

**Steps:**
- [ ] **Step 1:** Tests. Over 240 random frames with persistent state (K1's generator, extended):
  - textures created, updated mid-frame and destroyed at the frame's end;
  - targets;
  - deferred and eager NV2A draws, both lowerings, points and lines;
  - fixed-function and pre-transformed draws;
  - the opaque material with changing alpha;
  - compat on and off.

  Check that each `DrawPlan` equals a reference computed the pre-D23 way: K1's emitter order of copy, proof,
  `derive_ids`, inputs, blend, words and blocks, with the reference's own deriver and `UniformPlanner`. Also check:
  - `passes` equals `plan_passes` on a reference history;
  - an error frame (bad index range, index 64,000, KeyTable full via a tiny capacity) gives the same message as today
    and leaves the next frame's state as if the bad frame had been refused;
  - digests are equal across two preparers fed the same frames;
  - a frame over 1,024 draws grows its plan and counts it.

  Expect FAIL.
- [ ] **Step 2:** Implement D23.3's order exactly. Run both presets.
- [ ] **Step 3:** Run `gxm_draw_bench` (win-x86-release, three runs) and record `prepare` and render-side ns a draw in
  the commit message (PC ratios only). Commit.

### Task F7: the Vita core executes plans

**Files:**
- Modify: `libs/rhi/src/gxm/m17/vita/renderer_vita.cpp` (`preparer()`, `execute_prepared`, `execute` as inline;
  counters and `prepare` into the scopes and windows), `draw_vita.{h,cpp}` (`draw(frame, call, const DrawPlan&, ...)`,
  the block-index rule of D23.3a, sampler words from the plan, the plain copy as `std::memcpy`), `program_cache_vita.*`
  (resolve by the plan's `PairKey`; on a miss, `effective_blend` from the draw, with a debug check that its
  `blend_bits` equal the plan's), `texture_arena.{h,cpp}` (no alpha), `README.md` (scope names)
- Test: `tests/cmake/vita_gxm/` (`test_draws_emitter.cpp`, `test_renderer.cpp`, the shim core's thread check)

**Steps:**
- [ ] **Step 1:** Shim tests:
  - the shim records the thread of `sceGxmInitialize`, and any `sceGxm*`, `sceDisplay*` or sysmem call from another
    thread is a violation;
  - `test_renderer`: a std::thread prepares frame N+1 while the main thread executes frame N (a barrier makes them
    overlap), for 200 synthetic frames; no violations, and the call log equals an inline run's;
  - K1's "a run that cannot be copied leaves the draw undecided" is replaced by "a prepared draw is decided before
    execute and is copied by the plain copy (proved at copy 0)";
  - the uniform test: a frame forced into a second slot rewrites the block a later draw names;
  - a plan for another frame number fails execute with the message.

  Expect FAIL.
- [ ] **Step 2:** Implement. Run the shim (WSL GCC, `-Werror`) and the Vita build (warning-free). Commit.

### Task F8: the GLES2 preparer

**Files:**
- Create: `libs/rhi/src/gles2/gles2_prep.{h,cpp}`
- Modify: `libs/rhi/src/gles2/gles2_backend.cpp`, `libs/rhi/src/gles2/texture_store.{h,cpp}`
- Test: `tests/rhi/test_gles2_prep.cpp`, `tests/rhi/test_sdlgpu.cpp` (the GLES2 runs of every scene, through `execute`)

**Interfaces:**
- Produces: `struct Gles2FramePlan final : rhi::FramePlan { std::vector<uint8_t> certified; }` and
  `class Gles2Preparer final : rhi::FramePreparer` (validate, AlphaTable, FVL decisions, certificate bits).

**Steps:**
- [ ] **Step 1:** Tests:
  - certificate bits and FVL decisions equal what the pre-D23 draw path computes, over random frames;
  - validation errors carry the same message;
  - the GPU scenes still pass within 2/255 through `execute` (inline prepare).

  Expect FAIL.
- [ ] **Step 2:** Implement. `opaque_certificate_.note(plan.certified[i])` sits where the decision is counted today
  (M17-D20). Run both presets with a GL driver. Commit.

### Task F9: ThreadSanitizer

**Files:**
- Create: `scripts/tsan_check.sh`
- Modify: `CMakeLists.txt` (`JSRF_SANITIZE=thread`: `-fsanitize=thread -O1 -g` on every target; refused with MSVC),
  `README.md`, `AGENTS.md` (Building and testing: one line)

**Steps:**
- [ ] **Step 1:** The script configures `~/.cache/jsrf-tsan` like README's Linux build (`-DSDL_X11=OFF -DSDL_WAYLAND=OFF
  -DSDL_UNIX_CONSOLE_BUILD=ON`, clang, `JSRF_SANITIZE=thread`, no translation), builds `jsrf_tests`, and runs
  `-tc="*frame prep*,*key store*,*gxm frame plan*,*FrameQueue*"` with `TSAN_OPTIONS=halt_on_error=1
  second_deadlock_stack=1`.
- [ ] **Step 2:** Add `TEST_CASE("gxm preparer on a stage thread under a pair-resolving reader")`. A real FramePrep in
  Thread mode with `GxmPreparer` over F6's random frames; the render side reads `keys().vertex/fragment/inputs` for
  every id of every plan, as `ProgramCache` does on a miss, and compares digests with an inline run.
- [ ] **Step 3:** Run it; expect no report. Prove the tool works: a scratch build that removes the lock from `release()`
  must report. Revert the scratch build. Commit the script.

### Task F10: PC game-level determinism

**Files:**
- Create: `tools/gxm_plan_check/gxm_plan_check.cpp`, built on request like `gxm_draw_bench`. It reads a
  `--record-dir` folder with `host_common/frame_record.h`, seeds the texture state from the first record's start state,
  and prepares every frame three ways (Thread, Inline, the F6 reference), printing the first differing frame and draw.
  It refuses folders inside the repository.
- Modify: `README.md` (the tool, with rule 3's warning)

**Steps:**
- [ ] **Step 1:** Deterministic GLES2 runs on the PC, `--renderer gles2 --gpu-vertices --deterministic`, of
  `fast_route213.txt` (to frame 2941) and `none.txt` (600 s), each three ways:
  - `--frame-prep thread`;
  - `--frame-prep inline`;
  - the pre-D23 build.

  Each has `--hash-log`, `--probe-frames` every 100 frames to `host`-side folders outside the repository, and
  `--stack-scrub`. Expect byte-identical hash logs, probe images and dhashes, equal `GLES2 opaque alpha` counts, and
  zero `shader cache: miss` lines. Run once with `-DJSRF_FAST_VERTEX_LOWERING=ON` (the Vita's value).
- [ ] **Step 2:** Record frames 1171-1441 and 1681-1980 with `--record-frames` from the Step 1 build, and run
  `gxm_plan_check` on them. Expect zero differences.
- [ ] **Step 3:** Record the folders and results in the spikes note. Commit the tool.

### Task F11: device correctness, timing and defaults (devkit owner)

**Steps:**
- [ ] **Step 1 (correctness):** Deterministic gxm runs of the four D15.4 routes with `--frame-prep thread
  --frame-prep-digest --gxm-strict-bank`, and the same with `inline`. Check:
  - hash logs byte-identical to `--renderer gles2 --gpu-vertices`;
  - zero bank misses;
  - equal certificate counts on both renderers and modes;
  - equal plan digests across modes;
  - probes to `host0:` within M17-D16.

  Then D15.2's Console Size headroom run (3,670,016 bytes) with the stage: the boot and exit memory lines, and the
  stage's stack high-water mark read from its 0xFFFFFFFF fill.
- [ ] **Step 2 (timing, gxm):** Reboot, Console Size, `--catch-up 1`, no probes, fast_route213 for 180 s, with
  `--thread-census` and `--gxm-scope-windows` at D17's windows. Run interleaved:
  - (A) `--frame-prep inline`;
  - (B) `thread`;
  - (C) `thread --frame-prep-core 2`;

  as A-B-C-A-B-C-A-B-C on one SELF, with the K2 build's arms if K2 is adopted. Add a NORMAL-priority arm (a scratch
  switch) only if B shows render waits above 1 ms a frame. Then the attract demo with A and B. Record:
  - window medians and S;
  - `prepare` and render scopes per window;
  - the `frame prep:` line: takeovers, render waits, plan waits;
  - per-CPU idle and per-thread run time;
  - the game's acquire waits.
- [ ] **Step 3 (timing, GLES2):** The same A-B series for `--renderer gles2 --gpu-vertices`, and for the Vita's default
  GLES2 (CPU vertices: the stage does validation and the certificate only).
- [ ] **Step 4 (decide):** For each renderer, set the default by D23.7's rule (thread beats inline by more than S in
  garage or gameplay and loses by no more than S anywhere; the pinned and NORMAL arms by the same rule). Change the
  defaults in `host_common/cli.cpp` and README in one commit. Write the numbers in
  `notes/2026-10-17-m17-gxm-spikes.md`, section "Frame preparation (D23)".
- [ ] **Step 5:** If GLES2 keeps thread mode, D17's GLES2 arm runs with it from then on, and the spec says so (D17
  amendment). GXM becomes the Vita's default only when D17 passes on the build that would ship.

### Task F12: close-out

**Files:**
- Modify: the M17 spec (D23 status: built, the defaults chosen, the measured savings replacing D23.9's projections),
  `AGENTS.md` (the rendering-rules line of D23's amendments; layout: `frame_prep.*`, `tools/gxm_plan_check`,
  `scripts/tsan_check.sh`), `README.md` (status paragraph)

**Steps:**
- [ ] **Step 1:** Run the full suite on both presets (real-game integration tests included), `scripts/portable_check.sh`
  and `scripts/tsan_check.sh`, the shim, and the Vita build. Expect warning-free and green.
- [ ] **Step 2:** Commit. The milestone's whole-branch `sdd-reviewer` review covers D23.

---

## Risks

- **No free core.** F0 is the gate. The LOW priority and takeover keep a starved stage from costing more than inline,
  except for a stage preempted in the middle of `prepare`. That case is counted, and is the NORMAL arm's reason to
  exist.
- **The next limiter.** If K1 already brings the render thread under the game thread's time in gameplay and garage,
  D23 gains nothing in FPS there. F0 will say so before anything is built.
- **Heavy-scene loss.** A stage on the game thread's core would slow the heavy scene. LOW priority and D17's no-loss
  rule cover it, and the census shows where the stage ran.
- **A missed shared object.** D23.5's table is the audit. ThreadSanitizer (F9) and the shim's thread check (F7) are the
  tools that catch what the table missed. Statics in the code `prepare` calls were checked: there are only constant
  tables (`program_keys.cpp`'s hex digits and `vertex_inputs.cpp`'s attribute names).
- **The K2 interaction.** A parked recording plus the stage's frame leaves the game thread fewer free recordings. F11's
  acquire waits measure it. A fourth recording does not fit Console Size.
- **K1's NEON copy.** With no PLD, it may be slower on the device than `memcpy` (S6: 38.5 against 16.9 ms per heavy
  frame). D23's plain copy is `memcpy`, and K1's owner should check `copy_run` on the device either way.

## Review findings (two reviewers: threads and correctness; performance and cores)

### threads and correctness

- **[blocker] The two-plan handoff lets the stage prepare a second frame while Ready is still full**
  - Problem: D23.4 step 1 has the stage wait only until "a plan is Free and the role is free". It never checks that Ready is empty, yet D23.2 asserts that "Ready holds at most one frame". With two plans this is reachable: 1. The render thread finishes frame k and calls release(A). F3 requires release to run before frame_executed, where --render-stall sleeps; slow pump_events, frame_presented and K2's top-of-turn recycling also fall inside this window. 2. Ready still holds k+1 in plan B. 3. The stage wakes on free_cond, finds A Free and the role free, pops k+2 (the game holds the third recording and has pushed it) and prepares it. 4. It then has to "put the frame and plan in Ready", which is occupied. If it overwrites, three things follow: - Frame k+1 is lost, including its texture creates and uploads. TextureArena never sees them, and a later draw fails with "texture N is neither in the texture arena nor a colour target". - Its recording is destroyed instead of recycled. FrameQueue::recycle_locked never refunds the owner, so the Vita's 3-recording budget shrinks for good. - Each repeat moves the game thread closer to blocking forever in acquire_frame. If it does not overwrite, the spec has no state for a plan that is prepared but has no slot to go to. The window is certain with --render-stall, and on the desktop while a window drag blocks pump_events.
  - Fix: Make the stage's wait condition `ready_empty && plan_free && role_free`. In take() step 1, notify free_cond when it moves the frame out of Ready, otherwise the stage misses the wake-up. Assert in the publish step that Ready is empty. Add an F2 test: the render side stalls between release() and take() for longer than several prepares. The stage must then prepare nothing more, and no recording may be lost; check with the queue's spare count.
- **[important] The stage holds the role while it waits in pop_wait, so takeover almost never fires and a starved LOW stage blocks the render thread**
  - Problem: The stage takes the role before `queue.pop_wait(frame, kFrameWaitNs)`. On every 16 ms timeout it releases the role and loops, and it retakes the role at once, because its wait condition is already true and it is the thread that is running. In steady state the render thread therefore almost never finds the role free, and D23.7's layer-1 takeover rarely happens. When the game pushes a frame, only the stage, at priority 191, can pop it. If the three CPUs are busy with threads of priority 160 or higher, the render thread blocks on ready_cond until the scheduler gives the 191 thread a core. Such threads are: - the game thread, which keeps running after its push; - the two xd3d8 vertex workers on the Vita's default GLES2 with CPU vertices; - guest threads at HIGH 112; - the timer/DPC thread. The render thread's frame latency then depends on the lowest-priority thread in the process. This is priority inversion. It hits hardest in the heavy scene, which is game-bound and keeps every core busy. It also breaks two claims: - D23.7's "A stage that cannot get a core therefore costs nothing beyond inline mode" is false. - D23.6's "on the Vita ... nothing is dropped" is false. While the stage sits unscheduled in pop_wait with the role, the render thread recycles k and the game pushes twice. The queue reaches capacity 2 and FrameQueue::push drops a frame.
  - Fix: Do not hold the role while waiting for a frame: - Add a FrameQueue call that waits for a frame without popping it (`wait_for_frame(timeout)`). - The stage waits with it, takes the role under FramePrep's lock, then calls `pop_wait(frame, 0)`. Pop order stays serialized by the role. - Whenever Ready is empty and no one is preparing, the render thread may take the role and pop first. - For preemption in the middle of a prepare, raise the stage to the render thread's priority while it holds a popped frame, and lower it again when it publishes. - In F11, count render waits during which the stage was runnable but not running (thread census, run clocks).
- **[important] LOW priority (191) ties with the game's own LOW threads, including CRI's server thread**
  - Problem: xkrnl's `host_priority` (libs/xkrnl/src/ps_thread.cpp:21-26) maps every Xbox increment of -2 or below to XPLAT_PRIORITY_LOW. On the Vita that is SDL's VITA_THREAD_PRIORITY_LOW, 191 (external/SDL/src/thread/vita/SDL_systhread.c:40). CRI's server thread runs at Xbox priority -15 ("the server thread at priority -15 must still get CPU", notes/2026-10-02-m3a-surface.md:391), so on the Vita it already sits at 191. D23.7 says "At 191 the stage runs only on time no game, render, audio or CRI thread wants". That is not true: the stage ties with CRI's server. By the design's own fact 4, the Vita does not time-slice equal priorities. Two failures follow: - With the game and render threads on two cores, a stage prepare of 10-30 ms (heavy, D23.9) holds the third core while CRI's server is ready on the common queue. Stream refills and file completions wait the length of a prepare, and a game thread blocked on CRI stalls. - The reverse also happens: CRI's server holds the core, the stage cannot finish, and through the role the render thread waits too. Neither case is measured in F0 or F11.
  - Fix: Measure CRI's server and the audio thread's ready-to-run latency in F0 and F11 (thread-census run clocks, audio-stream counters). Then pick one of the following, and gate it on those numbers rather than on fps alone: - Make prepare yield at bounded intervals, for example `sceKernelDelayThread(0)` every N draws or every 1 ms of work, so equal-priority threads take turns. - Choose a stage priority strictly between 160 and 191, and state that the stage then runs ahead of CRI's server.
- **[important] K2 interplay: the parking rule now waits on GPU fences while the stage is busy, the pipeline needs a fourth recording, and fact 5 uses the abandoned fragment-fence arm**
  - Problem: (a) D23.4 keeps K2's rule "when take returns nothing and a recording is parked, wait for the newest parked fence". Under D23, take(0) also returns nothing whenever the stage is mid-prepare. The render thread then blocks in a GPU vertex-notification wait instead of on ready_cond, and the Ready frame it could submit waits until the fence passes. That serializes the render thread with the GPU's vertex job. The case is common. D23.9's own K1+K2 projection has render at 2-4 ms against a stage at 9-12 ms, so the render thread finds the stage mid-prepare almost every frame. K2's own counters already show 2,655 fence waits with the queue empty, 13.8 s over 5,400 frames. (b) Depth. K2's steady state is the game's recording, one executing and one parked: three. D23 adds one Preparing or Ready, so four are needed. With three, the game waits for the parked recording's fence and then for the render thread's next turn in every render-bound frame. That contradicts D23.4's "same depth and the same game-side waits as today". (c) Fact 5 and D23.8/D23.9 take K2's 36.56 fps gameplay from the fragment-fence arm (spikes note series 1). The vertex-fence arm, which M17-D5a item 4 adopts, gave 47.76 fps in gameplay with execute at 17.8 ms of a 20.9 ms frame. D23's K2 baseline and its projected value are therefore built on the wrong run.
  - Fix: In thread mode, while anything is parked: - wait on ready_cond with short timeouts, and recycle parked recordings by polling `arena_fence_passed()`, which never waits; - block in `wait_arena_fence` only when FramePrep reports that no thread holds a popped frame. Evaluate four 6 MiB arenas: the same 24 MiB as K2's three 8 MiB blocks. The census peak of runs is 5.17 MiB and fast_route213's 5,260 KiB, so they fit, with the over-arena heap fallback as today. Redo fact 5, D23.8 and D23.9 against the vertex-fence K2 numbers.
- **[important] The NV2A uniform block layout depends on the program the render thread resolves, and the stage cannot know it**
  - Problem: On main, `UniformPlanner::nv2a_constants(data, bounded_program)` (libs/rhi/src/gxm/m17/uniform_plan.cpp:295-313) takes `programs.vertex->bounded_nv2a` from ProgramCache::resolve (draw_vita.cpp:568). - A bounded relative-addressed program reads the padded block: 194 rows with a zero row at each end. - When a bounded key misses the bank, the draw falls back to the strict program (M17-D11), which reads the 192-row layout. - The reuse rule compares `padded` as well. D23.3a moves this planning into the stage's BlockPlanner with only "generation, snapshot and lowering", before any program is resolved. In a normal, non-strict run, a bounded key missing from the bank makes the stage plan the padded layout while the render thread binds the strict program. The GPU then reads every constant one row off, and the geometry is silently wrong. Reuse between a fallback draw and a non-fallback draw is also wrong. Strict-bank and deterministic runs fail on the miss instead, so the D15.4 gates never see it.
  - Fix: Leave NV2A block planning on the render thread, after resolve. It is two integer compares, two pointer compares and a pointer, with no copy, so moving it saves nothing. Move only the fragment and fixed-function blocks. Alternatively, have the plan carry only the constants pointer and row count, and let the render side choose padded or unpadded and include `padded` in its reuse check. Add an F6/F7 shim test: a bounded relative-addressed draw whose bounded program is absent from the bank.
- **[important] The determinism gates cannot pass as written: drops depend on timing, memo counters depend on threads, and hash-log headers differ between builds**
  - Problem: F10 runs on the desktop, whose FrameQueue has no recording budget, so it drops the oldest frame whenever the render thread falls behind. Cold GLES2 pair compiles on the PC are one such stall. Thread mode buffers one more frame (Ready), so thread, inline and pre-D23 runs drop different frames and execute different sets. As a result: - the `GLES2 opaque alpha` totals differ; - the every-100-frame `plan digest <frame>` lines differ wherever a multiple of 100 was dropped in one run but not another; - probes after a dropped back-buffer frame can differ. On the Vita, drops come back whenever the stage starves (see the role finding), so F11's "equal certificate counts ... equal plan digests across modes" is flaky as well. Memo counters (`inputs_misses`) differ between modes as well: - K1's `release_unused_programs` and the inputs memo evict on `use_count() == 1`. - In thread mode, prepare(N+1) runs while frame N still holds its snapshots, so entries are evicted one frame later than inline. - LRU victims then differ, and with them the miss counts. Finally, "byte-identical hash logs" against the pre-D23 build is impossible. The header carries host-sha1, and a compare between two hybrid logs refuses a different host-sha1 (host_common/lockstep/header.cpp:81).
  - Fix: Run the F10 and F11 correctness series with no drops: a producer-waits queue (`--recording-budget 3`, or preserve_all semantics for deterministic gate runs), and assert that the queue reports 0 dropped. Compare digests keyed by frame number. Exclude memo hit and miss counters from `digest()`. Compare hash-log bodies, or use the existing `--hash-compare` path, instead of whole files across builds.
- **[minor] KeyTable reader hazards beyond the deque**
  - Problem: Splitting values into a KeyStore fixes the deque, but three other paths still let the render thread touch stage-written state: - (a) `GxmFramePlan::digest(const KeyTable&)` hashes keys "by canonical hash". If it reads the stage-only `hashes_` vector, which reallocates on append, it races with the stage when it runs on the render thread, where the digest is logged. - (b) If `KeyStore::at()` bounds-checks against a size or count the writer updates, that is a data race. TSan in F9 would fail the gate on it. - (c) `ProgramCache::resolve(const DrawKeys&, const VertexInputs&, ...)` interns into the shared table (program_cache_vita.cpp:337). Any render-side caller would write the stage's table.
  - Fix: Compute the digest in prepare and store it in the plan, or recompute key_hash from the published values. Keep `at()` free of writer-mutated fields, or make the count atomic. Remove the interning overload from ProgramCache, which the const KeyTable& forces anyway, and move its test and fixture callers to the preparer.
- **[minor] The pinned arm at priority 127 outranks the game and render threads**
  - Problem: On the Vita a lower number means a higher priority, so 127 is above the game and render threads at 160. A stage pinned to CPU2 at 127 preempts the game or render thread whenever either is running on CPU2 (both are unpinned). It also shares CPU2 with libgxm's display-queue thread. This is the opposite of "free core time", and arm C in F11 would measure a policy D23.7 does not intend.
  - Fix: Use a pinned priority numerically above 160 if the SDK allows a one-CPU mask outside the individual-queue range, or pin the game and render threads off CPU2 in that arm. State in D23.7 what the arm actually tests.
- **[minor] F0's GO test (a) counts K2's fence waits as render waits**
  - Problem: On the K2 build, the game's acquire waits also include waits for parked recordings whose GPU fence has not passed. K2's run had 257 such waits, 2.5 s in all, and they happen when the GPU is the limiter. Criterion (a), "the game's acquire waits are at least 1 ms a frame (the game waits for the render thread)", can then read GO when the GPU, not the render thread, limits the frame.
  - Fix: Split the game's acquire waits into those during which only parked recordings were outstanding and the rest, and apply (a) only to the rest. Alternatively, require (b) together with the render thread's pop-wait time being near zero.
- **[minor] F6 expects error frames to leave no trace, but prepare applies state before its draw-level checks**
  - Problem: F6 expects an error frame (index 64,000, a full KeyTable, an inputs failure) to leave "the next frame's state as if the bad frame had been refused". But D23.3 applies the frame's AlphaTable and KeyDeriver uploads, and interns ids for earlier draws, before those per-draw checks run. Interned ids are permanent. The test as specified will fail, or will push someone to add an untested rollback path.
  - Fix: Either state that a failed prepare leaves partial state, which is today's renderer behaviour and harmless because the run ends, or make prepare two-phase and specify how it rolls back. Write the test to match whichever is chosen.

### performance and cores

- **[blocker] The measurements already say no window can gain from the stage, and fact 5 and D23.8 rest on stale K2 data**
  - Problem: The design was saved at 19:56:42. K2's series 2 (JSRF-s6b-*, the last run finished 19:56:33) was not in it. That series overturns fact 5 and the claim in D23.8 that the stage is worth more with K2. With the vertex fence, zero-copy gameplay rose to 47.76 fps (+9.3% over 43.70). Over the same runs `keys and plans` grew from 6.3 to 10.8 ms and execute stayed at 17.5 to 17.8 ms. Adding 4.5 ms of render-thread work cost no FPS, so gameplay is not limited by the render thread. K2's scratch counters (arms.py s6b) agree: in gameplay the render thread sat idle in fence waits with an empty queue for 2.36 ms a frame (frames 1785-2385: 250 waits, 1.42 s), and the game waited for storage only 0.23 ms a frame. Without K2 (the s6b gxm copy arm), the game waited 0.2 ms a frame in gameplay while the render thread was idle about 5 ms of 22.9. So the stage can win nothing in gameplay with or without K2. The garage figure ('about 28 of 31.6 ms, 89% busy') was never measured in the garage. It is the diagnostic's frame 1599-1699 chunk (41.0 ms × 0.67). Only 22 of those 100 frames are garage, and in that diagnostic run the garage itself ran at 3.5 to 6.8 fps (JSRF-bu-diag-gxm game-final.log). The clean run shows frames 1622-1680 at about 42 fps, which a 27.5 ms render thread could not reach. The only window where the game waited on the render thread is the copy arm's frame 1200-1800 chunk: 122 waits, 0.75 s, not yet tied to frames. That points at the heavy scene (or a loading transition), which the design dismisses ('D23 cannot help it') and which F0's GO rule leaves out. D23.9's 'K1 + K2 + D23 gameplay render 2-4 ms' also conflicts with K2's measured 'scenes and draws' of 4.6-5.0 ms, which stays on the render thread.
  - Fix: Rewrite fact 5, D23.8 and D23.9 from the s6b series. Answer the user that D23 is measured, not planned. Measure the render thread's time per window with K1's --gxm-scope-windows before any projection. Add heavy (copy arm) to F0's candidate windows and attribute the game's acquire waits to frames. Meanwhile prefer levers that remove work rather than move it, such as caching the certificate by vertex buffer (M17-D12 lever 5).
- **[blocker] At LOW (191) the stage shares a no-preemption queue with CRI's ADX server, and the gates cannot see the damage**
  - Problem: CRI's SVM/ADX server thread (0x0013B2A0) has Xbox priority -15. host_priority() in libs/xkrnl/src/ps_thread.cpp maps that to XPLAT_PRIORITY_LOW, which is 191 on the Vita: the same level the design chooses for the stage. Vsync threads resume the server once per vblank to run ADX streaming (m3a-surface §6). When the game needs the server, cri_server_handshake (0x0013B110) raises it to the lock priority. On the host that boost does nothing: KeSetBasePriorityThread on another running thread only stores the value ('cannot change another running thread's host priority'). The SDK scheduler does not time-share: an equal-priority thread never preempts. Scenario: in the heavy scene, a vsync thread resumes the server while the stage is 5 ms into a 12-17 ms prepare (20-30 ms with K2), and the other two cores run the game and render threads. The server waits until the prepare ends, so ADX misses one or more vblanks. If the game thread is in the handshake at that moment, it spins in 100 us delays until the server runs, which stalls the thread that limits the frame. The design's claim that 'at 191 the stage runs only on time no game, render, audio or CRI thread wants' is false. Deterministic mode serialises threads through the run token, so F10 and F11's hash and probe gates cannot catch this, and D17 measures only FPS.
  - Fix: Keep the stage off the ADX server's level. Either let xplat set exact numeric priorities on the Vita and move guest IDLE to 190 (the server then preempts the stage), or make the cross-thread priority boost work through the registered thread UID (sceKernelChangeThreadPriority). Add to F0 and F11 the server's per-vblank wake-to-run latency and the handshake's wait count, and a device audio check (underruns, handshake errors) as a no-loss gate for thread mode.
- **[important] With K2's parking, the render thread blocks on a GPU fence while the stage's plan is about to be ready**
  - Problem: D23.4's K2 rule: call take with timeout 0 while anything is parked, and wait for the newest parked fence when take returns nothing. Under zero-copy every executed recording is parked, so take(0) runs after every frame. It returns false whenever the stage still holds the role mid-prepare. That is the expected steady state with K2: D23.9 gives the stage 9-12 ms against the render thread's 2-4 ms. The render thread then enters sceGxmNotificationWait for frame N's vertex fence. In s6b those waits averaged about 5.1 ms (zcv4: about 2,600 waits, 13.3 s; 5.7 ms each in gameplay). If the stage posts N+1 to Ready 1 ms into the wait, the render thread does not see it for about 4 more ms. The overlap D23 exists for is lost exactly when the pipeline is behind, and the time shows up as fence wait, not as 'render waited', so the frame-prep statistics hide it.
  - Fix: Make take() report three states: Ready, StageBusy (role held with a popped frame), or NothingQueued. Block on the fence only on NothingQueued, or when the producer is actually blocked in acquire_frame (expose that from FrameQueue). On StageBusy, wait on ready_cond in short slices and check fences without blocking (arena_fence_passed) between slices. Add a render-loop doctest: stage busy plus a parked recording must take the Ready frame without any fence wait.
- **[important] F0's GO criteria can pass in a window the render thread does not limit**
  - Problem: (a) 'The game's acquire waits are at least 1 ms a frame' counts every wait for recycled storage. Under K2 those are mostly waits for parked recordings whose GPU fence has not passed. In s6b zcv4, frames 1197-1785, the game waited 0.70 s while the render thread sat 3.25 s in fence waits with an empty queue. (b) 'Render busy at least 85%' holds in K2 gameplay (17.8 of 20.9 ms), yet that window was limited by the game thread (2.4 ms a frame of render idle, +9.3% FPS with no render-time change). (c) Summed idle at least 1.5 × the moved work says nothing about whether that idle time falls between push(N+1) and the end of execute(N), the only time the stage can use. So F0 could return GO and start F1-F12 for a gain that cannot happen.
  - Fix: Classify each acquire wait by who holds the oldest outstanding recording: parked for a fence, Ready or queued, or executing. Require render-attributable waits of at least 1 ms a frame. Require the render thread's idle time (pop waits plus fence waits with nothing queued) to be under about 0.5 ms a frame. Measure idle time inside the overlap interval: the per-CPU idle between the frame's push and the end of execute, from the census samples.
- **[important] The default path (inline) is never timed against the pre-D23 build, on either renderer**
  - Problem: Inline stays the default until F11 decides, and stays the default for good if thread mode never wins. Inline does strictly more work than K1. It runs a separate FVL scan instead of K1's fused copy and proof (+0.4 ms gameplay, +2.4 ms heavy, by the design's own figures). Fragment and fixed blocks are copied twice: into plan.block_bytes, then into the slot. It writes and reads DrawPlans and BlockRefs. On GLES2 (F8) the certificate and FVL scans are hoisted out of draw(), where today they read each draw's vertices just before bind_draw_buffers' glBufferData copies the same bytes. That copy now reads cold lines: from L2 at best, from DRAM for heavy's 5 MiB (2 MiB shared L2). GLES2 is the shipping Vita renderer and D17's bar. F10 compares hashes and digests with pre-D23, but F11 times only inline, thread and pinned. A regression in the shipped default, or a lowered D17 bar, would pass every gate.
  - Fix: Add a pre-D23 arm to F11 for both renderers, with D17's no-loss rule (no window loses more than S). If thread mode is not adopted, the default must be the pre-D23 path: keep K1's fused copy and GLES2's per-draw order behind the non-stage mode, and keep D23 out of the shipping path.
- **[important] The stage holds the role while it waits for a frame, so the takeover rarely fires and a delayed stage leaves the render thread idle**
  - Problem: D23.4: the stage takes the role and a plan, then blocks in pop_wait. The render thread may take over only when no one holds the role, so it can never take over while the stage waits for a frame, and that is the usual state in game-bound windows. When the game pushes N+1, the LOW stage must be scheduled to pop and prepare it, while the NORMAL (160) render thread sits in ready_cond doing nothing. If the stage is runnable but not running (the ADX server at 191 is ahead of it in FIFO order, or higher-priority threads hold the cores), the frame waits. Inline, the render thread would have preempted a 191 thread at once. So D23.7's claim that 'a stage that cannot get a core therefore costs nothing beyond inline mode' fails. Each such frame costs the delay before the stage gets a core, plus two extra wake-ups, and holds the recording longer.
  - Fix: Do not hold the role across pop_wait. The stage waits for a frame without the role and takes the role only after a frame is in the queue. When the render thread finds nothing Ready, it pops and prepares itself, under the role. An idle render thread gains nothing by handing off. Add a doctest: a stalled stage that is waiting for a frame must not delay a pushed frame.
- **[important] The pinned arm at priority 127 outranks the game and render threads on its CPU**
  - Problem: Per the SDK (System guide, thread management), priorities 64-127 use per-CPU individual queues that each CPU serves first; 128-191 is the common queue. A stage at 127 pinned to CPU2 is therefore above every common-queue thread there, the game and render threads (160) included. They are unpinned, and the load balancer can place either on CPU2. Each time it does, the stage blocks that thread for a whole prepare (6-17 ms; 20-30 ms in heavy with K2). That is the very problem D23.7 cites against a NORMAL stage, but worse. CPU2 also runs libgxm's display-queue thread (D14). Arm C (F11) can lose the heavy window for this reason alone and skew the decision about pinning.
  - Fix: Measure the pinned arm at a common-queue priority (for example 176 or 190) with a one-CPU mask, accepting the SDK's warning about that pairing. Or measure it only after D14 pins the game and render threads to other cores. Report in F11 how often the game and render threads ran on the stage's CPU (lastExecutedCpuId, changeCpuCount).
- **[important] K1's latest commit (1f7c2d8) adds render-thread calls that would race the stage-owned memos**
  - Problem: The design audits K1 only through 6faa656. Commit 1f7c2d8 adds deriver_.release_unused_programs() at every frame's end in renderer_vita.cpp, and an inputs-memo sweep in DrawEmitter::end_frame, both on the render thread. D23.5 makes KeyDeriver's program memo and the inputs memo stage-only. Ported as they are, the render thread's release writes programs_[i] and program_addresses_[i] while the stage's program_memo() scans and replaces entries. Concrete crash: the stage evicts least-recently-used entry i (programs_[i] = ProgramMemo{snapshot}) while the render thread sees the old snapshot at use_count() == 1 and assigns ProgramMemo{} to the same slot. Two non-atomic shared_ptr assignments race, the old snapshot's count is decremented twice, and the snapshot is freed twice: heap corruption.
  - Fix: Move both sweeps into prepare(), at the end of a frame's preparation. List them in D23.5's table and in the 'statics checked' risk item. Extend F9's ThreadSanitizer test so the reader side runs the renderer's end-of-frame path while the stage derives keys.
- **[minor] The render thread's block-reuse memory can bind a uniform block from an earlier frame**
  - Problem: D23.3a: the render thread remembers, per kind, the last block index it wrote and that block's slot address and slot, and binds the remembered address when a draw's index matches 'while the frame is still in that slot'. Block indices restart in every plan, and the SlotRing has only 3 slots, each frame starting in the next one. Scenario: frame N writes fixed-function block index 1 in slot 0. Frames N+1 and N+2 write no fixed block but reserve other data, so the ring advances. Frame N+3 starts in slot 0 again and its fixed block is also index 1. The rule matches and binds frame N's address, which N+3 has already overwritten from offset 0 with its own runs or blocks. The draw gets wrong uniforms.
  - Fix: Clear the remembered index, address and slot at the start of every execute_prepared, or key the memory by the plan's frame number as well. Add a shim test where a block kind is skipped for two frames.
- **[minor] The bus cost of the prefetching scans is unmeasured, and the heavy scene is bus-sensitive**
  - Problem: Fact 2 adds a PLD that lifts the scans from about 124 MB/s (8.08 ms/MiB) to about 450 MB/s (2.24 ms/MiB). S6(c) measured only unprefetched NEON reads loading the bus (+0-1% on CPU0's pointer chase). Prefetched streams at 3.6 times the rate were never measured. In thread mode they now overlap both the game thread's latency-bound work (the heavy scene; S6 showed the slot copy adding 85-103% to a pointer chase) and the render thread's uncached slot writes, which execute(N) now packs into a shorter span. An inline-vs-thread A-B cannot separate this effect, because both arms carry the PLD.
  - Fix: Rerun S6's contention benchmark with the PLD scan on CPU1, alone and alongside an uncached copy, before F5 lands the PLD. Make sure the heavy window is part of the pre-D23 no-loss arm.
