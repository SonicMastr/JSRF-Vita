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
| + translation -O2 instead of -Os | 47.269 | +5.4%, text +27%: rejected |

FPS stays at ~17.4 (warmed median) in all of them: the GPU paces the frame. The
translation's text is about 9.8 MB at -Os and about 12.5 MB at -O2, so the Vita
builds it at -Os (spec M16-D13).

Correctness: integration_native (x64 MSVC DirectMemory) and Linux GCC/Clang
jsrf-native with DirectMemory + restrict match the hybrid's `--recompiled all` hash
log on all frames, both pairings.

Later changes, each measured against the build before it in the same window:

| Change | Measurement |
|---|---|
| Clocks after the renderer, 444/222/222/166 MHz (M16-D10) | warmed fps 17.45 -> 29.49 (+69%); game thread -20.7%; render-thread wall 78.5 -> 20.9 ms a frame |
| Dispatch page index (`game/src/recomp/runtime.cpp`) | game thread -3.8% and -6.1% (two pairs); `call_indirect` 2.52% -> 1.10% of CPU samples; 3.8-4.0x faster lookups on the desktop (`tools/dispatch_bench`) |
| Swap waits for flip n-2 (M16-D11), production build | warmed gameplay 29.97 fps (the old two-field cap) -> 34.23 fps; intro and menus 44.8 -> 59.92 fps |

With the clocks raised the frame is no longer simply GPU-bound: game-thread
savings now show in the frame rate, and the intro and menus reach full speed.
Gameplay at 34 fps still plays at about 57% speed (one tick per frame, above).

## Traps found

- With the base in a register, a guest spin loop with no call in its body can keep
  the polled dword in a register: CRI's idle-counter thread `0x0013B180` became
  `b .`. Every backward jump now passes `JSRF_RC_LOOP_BARRIER()` (a compiler-only
  signal fence; 4,888 back-edges), which restores the per-iteration reads.
- The measured private builds were the repository plus about 18 hash-pinned CMake
  overlays; the actual369 overlay replaced `host_native/boot.cpp` with its own startup
  source, so boot changes in the repository did not reach them. That chain is now
  folded into the repository (spec M16-D16): the production Vita build is the
  repository, built with `scripts/build_vitagl.sh production`.
- `scePowerSetArmClockFrequency(444)` etc. returned success before the renderer and
  left the clocks unchanged (the GPU clock reads 0 until vitaGL powers the GPU); the
  clock step now runs after the renderer and falls back to the power configuration
  modes C 0x00010880 and B 0x00000800 when the GPU still reads below 222 MHz
  (spec M16-D10).

## The plain repository build on the device (Stage B, spec M16-D16)

`build_vitagl.sh production`, `JSRF_VITA_RAZOR=OFF`, the default shader-cache
directory and tag:

- all four native installs log (model walker, collision gather, material record,
  attachment), and the clocks read 444/222/222/166 MHz;
- the boot reaches the native installs in about 3.9 s; the private build's 25.5 s
  preboot collision probe is gone;
- the first run on an empty shader cache compiled the generic combiner interpreter
  pair for about 300 s at renderer start, and a gameplay pair later stalled the
  render thread for 35 s, which tripped the game's own fatal-error path
  (`JSRF_FATAL.ERR`). A production install must ship or seed its shader cache
  (`JSRF_VITA_SHADER_SEED_DIR`) or make one warm-up run before play (spec M16-D15).

## Logic catch-up: what skipping the draw changes (spec M16-D12)

Question: may a tick run without its draw 0x00013930 and Present (game+0x74
set after the update) without changing the game's later logic? Answer: no.
The draw feeds two things back into later updates.

Method (hybrid host, `win-x86-debug`, deterministic unpaced, warm `Z:`,
`new_game.txt`, 120 virtual s): run A presents every tick; run B adds
`--skip-draw-every 2`, which leaves every odd game tick unpresented and waits
for the next field in place of its Present, so virtual time moves alike. Both
write `--tick-hash-log` (the three hashed regions after each mode-0 update,
before the draw); `--tick-dump` dumps chosen ticks for a byte comparison, with
heap pointers masked and the manager's task table (game+0x98, 0x1DF4 slots)
compared task by task. Comparisons use odd ticks, where both runs drew the
previous tick, so values the draw leaves behind agree.

- Ticks: both runs have the same 7,199 mode-0 ticks, game ticks 0 to 7,459
  (loading screens, menu and garage timing equal). The global generator
  0x0022E58C never differs.
- The hashes differ from tick 2 on in all three regions, because the draw and
  Present own words inside them. Logos and title (ticks 2 to 2,100): only
  draw- or Present-owned words differ: the device wrapper's state caches
  (0x001FA1D0, 0x00251D54/58/88), the clear colour 0x00264C14 (wrapper slot
  +0x60, 0x0014D020), a draw method's colour 0x001EC028/0x001EC040 (0x00024400),
  the Present wrapper's frame-rate meter (0x00154C30: 0x00264FF8/0x00264FFC
  and its heap object), the draw statistics game+0x7C..+0x88 (wrapper slot
  +0x2C), the draw lists and iterator game+0x7FAC/+0x7FB0/+0x83B4/+0x87EC..
  +0x87F4 and task+0x40, plus, on even ticks, what the last draw computed
  (view matrices 0x00264C60, texture transforms 0x0022E9C0 from 0x00159890,
  per-object depth keys). All 9 tasks equal at tick 2,100.
- From the attract demo (tick about 2,300) RNG2 0x00251F28 differs (tick
  2,401: 0x6E71 against 0x6111), the process heap's free lists and committed
  size differ, and later allocations land 0x3100 bytes apart. Task contents,
  pointers masked: 112 of 113 equal at ticks 2,401 and 2,601; 38 to 40 of 46
  at ticks 3,001 to 7,001. The rest are bytes no constructor writes (stale
  heap contents, some shaped like heap entries; e.g. task class 0x001CD5C8
  +0x10 and +0x12C4..+0x12CC) and one QPC-derived float of the media manager
  (class 0x001C4F68 +0x188): the draw and Present read QPC, and each read
  moves the virtual clock by 1 us.

The two couplings, found by logging every RNG2 step's return address
(pristine replacements, 0x00066950 hooked; experiment code, not committed):

1. In the draw only 0x0003E3C0 steps RNG2 (returning to 0x0003E3F2, 203
   steps in the run): the draw slot of the phased drawing object (vtable
   0x001CA490, `game/src/text/`) steps it every third call per object. The
   update steps it at 13 sites (the phased object's constructor 0x0003D810 and
   the particle spawner's 0x00061C3B..0x00062E94).
2. With that step sent to a dummy dword in both runs, RNG2 still diverges.
   The first differing tick is 2,304: run A spawns particles at every tick of
   the demo, run B only after drawn ticks. The emitter (vtable 0x001CB000)
   counts in +0x15C how often its draw method 0x00064E30 (slot +0x4C) found it
   in view (the wrapper's sphere test, slot +0x9C at 0x00153C50, CPU code) and
   in range (0x0005FE80, against +0x1544). Its update 0x00062F50 (slot +0x44,
   called only from the task runner at 0x00011089) returns without spawning
   while +0x15C is 0 (0x00062FE3) and clears it at 0x00063746. Each spawn
   (0x00062520) draws about 13 RNG2 values and allocates 0x88 bytes plus a
   trail array.

Neither can be kept cheaply on its own: both depend on the draw's traversal
and view (which phased objects are drawn, which emitters are in view).
Running the game's whole draw code on an undrawn tick and discarding only the
Direct3D work would keep every game-side write, since the visibility test is
the game's own CPU code. It saves only the draw entries: the repeat398
partition puts about 16.6 ms of a 49 ms instrumented Vita frame in draw
entries, 18.1 ms in object callbacks around them and 9.4 ms in update
children. Skipping the draw outright saves all but the update (about 7 ms a
tick at 444 MHz, estimated), so 2 ticks and 1 draw fit about 34 ms, but
changes particles and RNG2 as above.

## Catch-up in production (spec M16-D12, ruling of 2026-10-17)

The user approved the policy above ("I approve catchup ticks"), and it is in the
repository as `--catch-up <n>` (1 to 4, 1 = off; default 3 on the Vita's
`jsrf-native`, 1 on desktops; never with `--deterministic`):
`host_common/pacing/catch_up.{h,cpp}` decides per mode-0 tick from a fake- or
real-clock lag against the 59.94 Hz tick rate, and the draw-tick hook (0x0015FA20)
sets game+0x74 for the ticks it picks. The constants and their reasons are in the
spec. What the unit tests (`tests/host_common/test_catch_up.cpp`, fake clock)
establish about the policy:

- 60 shown fps: no skips. A shown frame of 26 ms with 5 ms for an unpresented
  tick: 1.8 ticks per shown frame (not 26 / 16.68 = 1.56, because the
  unpresented ticks cost time too: 26 + 5k = 16.68 (1 + k), k = 0.8) and 59.94
  ticks a second.
- A shown frame of 80 ms is bounded by the cap: n ticks per shown frame, at most
  n - 1 in a row.
- A gap of more than 250 ms between ticks re-anchors; a 220 ms hitch is clamped
  to n periods and paid back by about 3 skipped ticks.

What it does not establish: how the game feels, or that the Vita holds 59.94
ticks a second (the update alone is about 7 ms a tick at 444 MHz, estimated
above, and 2 ticks and 1 draw fit about 34 ms). That needs a device run, judged
by the pacing line's `game <T> ticks/s`, not by the shown fps: with catch-up on,
a median by presented-frame index no longer lines up with scene time.
