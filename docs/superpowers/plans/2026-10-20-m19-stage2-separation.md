# M19 stage 2: separating the draw from the next update (plan)

Spec: `docs/superpowers/specs/2026-10-20-m19-pipelined-draw-design.md` (M19-D4). Stage 1 is done: `--draw-thread serial`
is hash-identical, and on the devkit the title's update is 12.7 ms and its draw 28.8 ms a frame.

## Inputs

The word-level trace of 2026-10-17 (`m18-coupling.md`, outside the repository; summarized in facts note §4) names the
conflicts. Stage 2 treats them in order of harm: what corrupts shared scratch or reaches freed memory first; torn but
harmless reads (poses, particles, trails a step newer) are accepted, as MH3 accepts them.

A conflict tracer (host page protection on the PC, as MH3's development trace was) checks for anything the 2026-10-17
trace missed. It comes after the known treatments, and is not needed to start them.

## Tasks

Every task: test first, both presets warning-free, deterministic `serial` still hash-identical, commit.

1. **The matrix stack per thread** (WAW, used by both phases every tick).
   - What is shared: the pointer `0x00264C04`, the top `0x00264C10` and the cells.
   - Every referencing function is an MMATRIX row (`0x001BA8A0`-`0x001BB9C0`, decompiled in `game/src/matrix`); a scan
     of the translation for the addresses confirms no translated function references them.
   - The draw thread gets its own pointer, top and cells (a guest block of its own). The decompiled rows reach them
     through one accessor that reads a thread's matrix context.
2. **The two shared scratch areas.**
   - `0x00231D40..0x002322E0` (`transform_points` output; an immediate in 17 functions) and `0x00264BB4` (the x87
     round trip; 17 functions).
   - For each function, the trace says whether the draw side calls it, and whether the scratch's use ends inside one call
     (only the stored pointer at `0x000A6DC0`'s object `+0x89C` outlives one).
   - Draw-side users whose use ends inside a call get a native wrapper that holds a scratch lock around the translation.
     The rest are decompiled with a per-thread scratch.
3. **The heap.**
   - Confirm that `game::crt::malloc` and `free` and XAPI's heap enter their critical section, so the two threads
     serialize on it.
   - While a job is open, frees on the game thread are deferred (`game::crt::free` queues the block) and applied after
     the next join (MH3's `DeferFree`). Test: a block freed during a job stays allocated until the join.
4. **Task deletion.**
   - The native late update walk (`task_walk.h`, `0x00011D00`) joins the open job before its first deleting destructor of
     a tick.
   - `0x00011B90` (deletes children) and any other deleting-destructor caller the trace lists join too.
5. **Update-side Direct3D.**
   - State-only calls on the game thread while a job is open (`SetRenderState_FogColor`, `SetGammaRamp`) are queued into
     the job and run after it on the worker.
   - `0x00150970`'s writes to `0x0019DED8` and `0x0019E22C..0x0019E238` are queued the same way, through a native
     override of it.
   - Calls whose result the game uses (`CreateVertexBuffer`, `D3DVertexBuffer_Lock`, `D3DResource_Release`) join first.
6. **The real draw thread.**
   - A guest thread of its own (`PsCreateSystemThreadEx` with a host routine): its own KTHREAD, KPCR and guest stack,
     with the game thread's TLS area copied at each handoff.
   - Pinned to its own CPU at the game thread's priority (the stage-1 census: the common queue is not enough).
   - Used by `overlap` only; `serial` keeps impersonation.
7. **Stage 3 hand-off:** `--draw-thread overlap`, the joins' accounting line, and the devkit soak. Planned separately
   once tasks 1-6 pass.

## Progress (2026-10-20)

1. **The matrix stack per thread: done.** `xmem::thread_tag()` (TPIDRURW on the PS Vita, a `thread_local` elsewhere)
   says whether the caller is the draw thread; `game::matrix::stack_global` maps the stack's globals to the draw
   thread's copy, which `init_thread_stack` lays out and `copy_thread_stack` brings to the game thread's depth, cells and
   scratch matrix at each post (it refuses a swapped stack: that tail then runs on the game thread).
2. **The scratch areas: done.** `0x00186A90` decompiled (`math::reciprocal`), so no function reads `0x00264BB4` back;
   the transform scratch's 19 users join the open job off the draw thread in `overlap` (`scratch_lock.h`; a lock could
   deadlock against a join made while holding it).
3. **The heap: done.** The process heap is serialized by its own critical section (heap survey); `game::crt::free`
   takes a filter, and `deferred_free.h` keeps the update's frees during a job and frees them after the join.
4. **Task deletion: done.** All five late walks are native (`0x00011D00` and the four with the late method at `+0x14`,
   `+0x20`, `+0x2C`, `+0x38`), and each calls `set_task_delete_hook`'s hook before each killed task's deletion.
5. **Update-side Direct3D: the join is done.** xd3d8's `set_foreign_entry_hook`: an entry from a thread that is not the
   front's calls the hook, which joins, and runs as the front's (`joined_entries`). The queue waits for the joins'
   accounting: the D2 amendment moves MID, and with it GammaRamp, FogColor and the wrapper's calls, into the job.
6. **The job is the turn's tail** (spec M19-D2 amendment): the recompiler's `SPLIT_ENTRIES` (`0x00013B24`,
   `0x00013F1C`, `0x00013F5C`; translation format 9). Next:
   - `serial` moves from the DRAW and Present overrides to the tail (`0x00013B24`), still hash-identical to `off`;
   - the real draw guest thread (`PsCreateSystemThreadEx` with a host routine; pinned, priority 96) with its matrix
     stack, TLS copy and front handoff (the game thread writes the front's owner before the post and after the join;
     the draw thread never writes it, so the entry check never reads a half-written range);
   - `overlap`: the steps of the D2 amendment, then the devkit captures of stage 3.

## First device run (p21, commit 30f2a415, 2026-10-20)

- `--draw-thread off`, the title (fast_route213 frames 1171-1441, Razor profiling SELF): 23.6 fps, update 15.1 ms and
  draw 34.4 ms a frame.
- `--draw-thread overlap` stopped the process at frame 1264 (a 532 ms render execute just before): the D3D recorder
  thread's `sceKernelSignalSema` returned `SCE_KERNEL_ERROR_SEMA_OVF`. The handshake's back posted a waiting front after
  every packet until the front ran; with the front not scheduled for a while, the posts passed the Vita semaphore's 255
  (SDL creates it with that maximum). Fixed: the back claims the wait (a compare-exchange of the front's flag) and posts
  once per wait (`tests/xd3d8/test_handshake.cpp` reproduces it: 200 posts before the fix).
- The pictures were wrong too, and the PC showed it once probed with a real renderer: the title from the wrong camera,
  its logo and menu missing, even with every job joined at once (no overlap at all). The draw thread had the matrix
  stack's copy while the render library reads the real stack through a cached pointer to its cell variable. Fixed by
  giving the copy to the game thread instead (spec M19-D4's table, amended): the PC probes of frames 1200 and 1380 now
  match `off`'s.
- Lesson: an `overlap` change is checked with PC probes against `off` before a device run; the null renderer shows no
  picture.
