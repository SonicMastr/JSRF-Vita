# M19 stage 1: the serial draw thread (plan)

Spec: `docs/superpowers/specs/2026-10-20-m19-pipelined-draw-design.md` (M19-D1, D2, D3). Executed inline (AGENTS, "How work is
organised"). Stages 2 and 3 get their own plans, written from stage 1's results.

## Design of stage 1

`--draw-thread serial` runs each draw job on a host worker that **impersonates** the game thread while the game thread
is blocked in the job's override:

- the worker binds to the game thread's kernel context (xkrnl's `bind_current_thread`: the same KTHREAD, KPCR, TLS and
  run-token slot);
- it loads its own `native::thread_cpu()` with the game thread's whole `Cpu` (registers, ESP on the game's guest stack,
  `fs:` bases, x87 and SSE state), runs the translation, copies the `Cpu` back and unbinds;
- the D3D front is handed to the worker for the job and handed back (xd3d8's owner check).

Nothing guest-visible changes: there is no new kernel object, no new stack, and no arena allocation (the worker binds
before it touches the kernel, so the kernel never adopts it). So `serial` must leave the same hash logs as `off`, in
deterministic mode too: the run token belongs to the context, and the game thread waits in host code, outside the
kernel.

Stage 3's `overlap` needs a real second guest thread instead. Stage 1 proves the job plumbing (the overrides, the
order, the `Cpu` round trip, the front handoff, kernel calls and guest callbacks from the worker), with unchanged
output.

## Tasks

1. **xkrnl impersonation** (`libs/xkrnl/include/xkrnl/kernel.h`, `src/kernel.cpp`):
   - `xkrnl::ThreadIdentity current_thread_identity()` (null when the caller is not an Xbox thread of the kernel);
   - `void impersonate(ThreadIdentity)`, `void end_impersonation()`.

   Tests in `tests/xkrnl/`: a host thread impersonating a guest thread sees its KPCR (`current_kpcr`) and owns a
   critical section as that thread; after `end_impersonation` it is no Xbox thread; impersonating allocates no pool.
2. **xd3d8 front handoff** (`libs/xd3d8/include/xd3d8/xd3d8.h`, `src/device.cpp`):
   - `xd3d8::FrontOwner take_front()` (the calling thread becomes the front: stack range, thread id; returns the
     previous owner);
   - `void restore_front(const FrontOwner&)`.

   Tests: entries from a thread that took the front count no foreign entry; after the restore they count again.
3. **The draw thread** (`host_native/runtime/draw_thread.{h,cpp}`):
   - the worker: an xplat thread and two semaphores;
   - `run_on_worker(Cpu&, Function)`;
   - `install_draw_thread(mode, installed, error)`: resolves 0x00013930 (RET 0) and 0x0014D090 (RET 4) through
     `dispatch_entries()`, keeps each slot's translation and overrides both with `override_with_function`;
   - one `draw thread:` line at exit: mode and jobs.

   Tests in `tests/native/test_draw_thread.cpp` with hand-built translated functions on guest memory: the `Cpu` comes
   back as the function left it (every field), ESP and the stack bytes are the inline call's, jobs run in order, the
   worker's `thread_cpu()` holds the caller's registers during the job, and a guest callback (`call_guest`) from inside
   a job runs on the worker's `Cpu`.
4. **Options and boot**:
   - `--draw-thread off|serial|overlap` in `host_common/cli`: `overlap` is refused until stage 3 ("--draw-thread
     overlap is not built yet"), exit code 2; `jsrf.exe` refuses the option;
   - `host_native/boot.cpp` installs after the decompiled rows and hot paths;
   - README options table and exit codes.
5. **integration_draw_thread** (`tests/integration/test_native.cpp`): deterministic fast_route213 on `jsrf-native`,
   `--draw-thread serial` against `off`, `--stack-scrub` on both. The hash logs must be equal.
6. **Device**: a Razor capture of the title with `--draw-thread serial` on the PS Vita: the run reaches the title and
   the census names the worker. No speed gain is expected (serial).

Every task: test first, both presets warning-free, commit. Then the portable check (no portable library changes
expected), `integration_native`, and the push to main.

## Results (2026-10-20)

- **PC.** Deterministic fast_route213 with `--draw-thread serial` wrote the hash log `off` wrote, over 3,597 frames and
  7,199 jobs. `integration_draw_thread` (new_game.txt against the hybrid host's `--recompiled all`) passes.
- **Devkit** (Razor profiling SELF of fd6a8cb7, fast_route213, title window 1171-1441):
  - the title runs with the draw on the worker;
  - the census gives stage 3 its numbers: the game thread (the update now) 12.70 ms a frame, the draw worker (DRAW and
    Present) 28.77 ms a frame, frames of 49.6 ms (a profiling build, as without the worker).
- **For stage 3.** The worker was created in the common queue (priority 160, any CPU; 1,019 CPU changes in the window).
  Overlapped, it needs a pinned CPU and the game thread's priority (spec M18-D5's layout), like the game thread.
