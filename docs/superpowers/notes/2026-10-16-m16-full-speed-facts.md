# M16: what "full speed" means and where the frame goes (2026-10-16)

## The game's tick rate

JSRF runs one fixed logic tick per presented frame, designed for 60 Hz (one NTSC
field, 16.68 ms). Game speed is the presented frame rate divided by 59.94.

- Main loop `0x00013F80`: `for (;;) 0x00013A80(game)`, game = `*(0x0022FCE0)`.
- `0x00013A80` runs one update `0x000123E0`, then, in mode 0, the draw `0x00013930`
  and Present (`0x0014D090` -> `D3DDevice_Swap` `0x00198F10`) unless `+0x74` is set,
  then increments game `+0x87E0` and `+0x87E4` (tick counters).
- Timers add the constant 1/60 (`0x001C4548`, 32 reads); no elapsed-time source
  drives the logic (QueryPerformanceCounter only times debug output and loading
  timeouts). PresentationInterval is ONE (M3a surface note section 1.1).
- The game's own unpresented ticks: loading screens (`0x00066440`: 4 of 5 ticks in
  mode 2, no draw and no vblank wait) and event transitions (`+0x74` via
  `0x0004D880`). Nothing catches up after a slow frame.
- Measured on the hybrid host (deterministic, `new_game.txt`, 120 virtual seconds):
  7,193 presents, tick 7,459; from frame 3600 on, ticks equal presents exactly.

So 30 fps on the Vita plays at half speed. Real-time speed needs ~16.7 ms per
presented frame, or a port-side logic catch-up (k ticks with Present suppressed per
shown frame, `k x tick + draw <= k x 16.68 ms`).

## Where a Vita frame goes (vertex400/recomp416 captures, 333 MHz ARM, 111 MHz GPU)

- The frame is GPU-bound at ~66-72 ms in the warmed fast-route213 window. The render
  thread spends ~25 ms CPU in "GLES2 passes" and 37-41 ms in vglSwapBuffers waiting
  for the GPU (display queue: 3 buffers, 2 pending). Game-thread savings turn into
  swap wait.
- GPU295 PMON: per frame ~49 ms vertex (TA) and ~55 ms fragment work on the one
  640x480 scene, overlapped across frames; fragment pipe ~97% busy.
- Game thread: ~49 ms/frame scheduled with Razor scopes (scopes cost ~9 ms/frame:
  every scope saves FPSCR and errno). Of that the draw `0x00013930` path dominates;
  the update `0x000123E0` is ~9.6 ms.
- The default clocks are ARM 333, bus 222, GPU 111, crossbar 111 MHz.

## Measured changes

Matched first runs, game-thread scheduled ms/frame (instrumented):

| Build | Game thread | Change |
|---|---:|---:|
| control (Codex chain through actual369) | 48.895 | |
| M16-D9 DirectMemory | 45.230 | -7.50% |
| M16-D9 DirectMemory + restrict | 44.836 / 45.520 (repeat) | -8.30% / -6.90% |
| + translation -O2 instead of -Os | 47.269 | worse (text +27%): rejected |

FPS stays at ~17.4 (warmed median) in all of them: the GPU paces the frame.

Correctness: integration_native (x64 MSVC DirectMemory) and Linux GCC/Clang
jsrf-native with DirectMemory + restrict match the hybrid's `--recompiled all` hash
log on all frames, both pairings.

## Traps found

- With the base in a register, a guest spin loop with no call in its body can keep
  the polled dword in a register: CRI's idle-counter thread `0x0013B180` became
  `b .`. Every backward jump now passes `JSRF_RC_LOOP_BARRIER()` (a compiler-only
  signal fence; 4,888 back-edges), which restores the per-iteration reads.
- The production Vita build is the repository plus private overlays; the actual369
  overlay replaces `host_native/boot.cpp` with its own startup source, so boot changes
  in the repository do not reach those builds until an overlay carries them.
- `scePowerSetArmClockFrequency(444)` etc. returned success before the renderer and
  left the clocks unchanged; the clock step now runs after the renderer and falls
  back to the power configuration modes (spec M16-D10).
