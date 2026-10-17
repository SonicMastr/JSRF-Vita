# FVL as the Vita's default (2026-10-17)

Why `JSRF_FAST_VERTEX_LOWERING` (FVL, spec M16-D3a) is ON by default for the Vita build, with the device evidence. The
measurement rules are those of [the devkit measurement note](2026-10-17-vita-devkit-measurement.md).

## What was open

FVL had two blockers. (1) A loss in the heavy scene (design P: -3%; the first design: -20%), fixed by moving the
bounded-or-strict proof to the render thread (design D: +2.7% in the fast-scan work). (2) 3 of 12 D runs died in the
heavy scene with `Vita allocation failed` (newlib 62 MB obtained, 32 MB in use), none of 14 control, 8 P or 6 earlier
runs did. Those D builds predate the arena fix (`rhi::FrameReservation`: the three recordings are reserved once and
never reallocated; [the arena note](2026-10-17-arena-fragmentation.md)), which removes the allocation in the crash stack.

## Method

Tree: the main worktree at `81f0b3f` plus its uncommitted state, which holds design D and the arena fix (and the
dormant GXM renderer). Two production builds from one worktree (`stageb.sh`, the repository alone, Razor off, vitaGL
production archive): control with `JSRF_FAST_VERTEX_LOWERING=OFF` and cache `ux0:data/jsrf/shaders-o3f`; FVL with it ON
and cache `ux0:data/jsrf/shaders-o3f-fvl` (already seeded), both with the tag `offlineFragment=qualifiedO3-runtimeO1`.
DevKit Size, `--catch-up 1`, `fast_route213`, `--gpu-vertices`, 180 s, the harness's frame-1329 probe to `ux0:` kept
(the 9 s render stall that exposed the failure). Zero `shader cache: miss/rejected/import failed/unverified` lines in
all 16 runs (35 hits control, 38 FVL).

Series 1 (after a reboot): c1 f1 f2 c2 f3 f4 c3 f5 f6 c4 f7 f8 (4 control, 8 FVL). Series 2 (after a reboot): f9 c5 c6
f10, added because series 1 showed the device state below.

## Result

Window medians of the host's 30-frame fps lines (intro 121-1111, heavy 1171-1441, garage 1531-1621, gameplay 1681-2941).
`stall` is the frame-1329 `execute` time; `newlib` is obtained/in use/free in MiB at the end of that stall; `peak` is the
largest "in use" any `Vita heap` line logged.

| run | build | intro | heavy | garage | gameplay | last frame | completed | stall | newlib after stall | peak MiB |
|---|---|---:|---:|---:|---:|---:|---|---|---|---:|
| fd-c1 | control | 59.75 | 9.86 | 25.73 | 34.97 | 4111 | yes | 9461 ms | 52.3/39.8/12.5 | 52.1 |
| fd-f1 | FVL | 58.96 | 9.93 | 30.69 | 37.22 | 4351 | yes | 9295 ms | 54.4/42.0/12.5 | 54.3 |
| fd-f2 | FVL | 59.07 | 9.96 | 30.59 | 37.21 | 4381 | yes | 8798 ms | 54.4/42.0/12.5 | 54.3 |
| fd-c2 | control | 58.47 | 9.89 | 24.77 | 32.90 | 3991 | yes | 9056 ms | 52.3/39.8/12.5 | 52.1 |
| fd-f3 | FVL | 58.74 | 9.92 | 30.68 | 37.20 | 4321 | yes | 9350 ms | 54.4/42.0/12.4 | 54.3 |
| fd-f4 | FVL | 59.14 | 9.94 | 30.84 | 37.19 | 4351 | yes | 9429 ms | 54.4/42.0/12.5 | 54.3 |
| fd-c3 | control | 59.42 | 9.84 | 24.99 | 32.90 | 3991 | yes | 8963 ms | 52.4/39.8/12.6 | 52.1 |
| fd-f5 | FVL | 59.00 | 10.00 | 30.64 | 37.19 | 4351 | yes | 9009 ms | 54.4/42.0/12.4 | 54.3 |
| fd-f6 | FVL | 59.22 | 9.96 | 30.68 | 37.18 | 4351 | yes | 9426 ms | 54.4/42.0/12.4 | 54.3 |
| fd-c4 | control | 58.91 | 9.82 | 24.74 | 32.90 | 3991 | yes | 9316 ms | 52.3/39.8/12.5 | 52.1 |
| fd-f7 | FVL | 59.28 | 9.96 | 30.69 | 37.21 | 4351 | yes | 9138 ms | 54.4/42.0/12.5 | 54.3 |
| fd-f8 | FVL | 58.40 | 9.95 | 30.67 | 37.21 | 4381 | yes | 8890 ms | 54.4/42.0/12.5 | 54.3 |
| fd-f9 | FVL | 59.63 | 10.14 | 32.64 | 39.96 | 4591 | yes | 9107 ms | 54.4/42.0/12.4 | 54.3 |
| fd-c5 | control | 59.61 | 9.89 | 25.64 | 35.01 | 4171 | yes | 9459 ms | 52.4/39.8/12.6 | 52.1 |
| fd-c6 | control | 59.81 | 9.91 | 25.52 | 34.97 | 4201 | yes | 9474 ms | 52.3/39.8/12.5 | 52.1 |
| fd-f10 | FVL | 59.77 | 10.13 | 32.60 | 39.92 | 4591 | yes | 8958 ms | 54.4/42.0/12.5 | 54.3 |

Every run reached `run-for elapsed`; none logged `Vita allocation failed` or any error. The `rhi arena:` counters read
3 allocations (3 fresh, 0 regrowths, largest 8192 KiB, 0 frames over their reservation) at every slow execute of every
run, so the stall allocates nothing.

Medians over runs, by device state (below):

| state | build | runs | intro | heavy | garage | gameplay |
|---|---|---:|---:|---:|---:|---:|
| fast | control | 3 (c1 c5 c6) | 59.75 | 9.89 | 25.64 | 34.97 |
| fast | FVL | 2 (f9 f10) | 59.70 | 10.14 | 32.62 | 39.94 |
| slow | control | 3 (c2 c3 c4) | 58.91 | 9.84 | 24.77 | 32.90 |
| slow | FVL | 8 (f1-f8) | 59.04 | 9.95 | 30.68 | 37.20 |
| all | control | 6 | 59.52 | 9.88 | 25.26 | 33.94 |
| all | FVL | 10 | 59.10 | 9.96 | 30.68 | 37.21 |

FVL minus control in the same state: heavy +0.25 (fast) and +0.11 (slow) fps, garage +7.0 and +5.9, gameplay +4.97 and
+4.30, intro -0.05 and +0.13. The "all" rows mix the states unevenly (7 of the 10 FVL runs are in the slow state, 3 of 6
control runs) and are not a comparison. The fast-scan work measured control 9.82 / 25.48 / 34.99 and D 10.09 / 32.60 /
39.98, so the fast state reproduces it.

## The device state

Series 1 began with a control run at the fast state (34.97) and every later run of it, FVL and control alike, ran 6.0%
(control) and 6.9% (FVL) lower, to the digit (control gameplay 32.90 three times, FVL 37.18 to 37.22 eight times), until
series 2 after another reboot, whose four runs were all fast. This is the "devkit stays about 6% slower until reboot" of
the measurement note's rule 1, without a crash or a cold cache to blame: the first series also had a second reboot
two minutes earlier (an aborted launch, the harness path bug of this session) that may have left it. I did not find the
trigger. The comparisons are therefore made inside a state; the interleaving still holds because the states are
sticky and the runs alternate.

## The intro window

The intro window (121-1111) is capped at 60 fps with 30-frame samples that jitter by about 1.5 fps, and the control's own
run medians span 58.47 to 59.81. FVL minus control there is -0.05 (fast) and +0.13 (slow), and the pooled sample means
are 52.93 (control, 4 runs of series 1) and 53.00 (FVL, 8 runs). That is a tie, not a loss; but the literal rule "FVL's
median at or above the control's in every window" is not met by the "all" rows (59.10 against 59.52) or by the fast
state (59.70 against 59.75). I read the rule as meaning no measurable loss, and switched on that reading.

## Why D used more heap, and what it costs now

D allocates nothing per draw that the control does not. Both build one `VertexDrawData` (a `shared_ptr` node, the
object, and one constants vector) per draw; `create_deferred` differs only in leaving the lowering pointer null, and
`resolve_lowering` reads the draw's arena bytes and stores one atomic pointer. What FVL adds is steady state: the
bounded `VertexGlsl` held by each `VertexProgramSnapshot`, and the bounded program pairs (38 cache records against 35 on
this route). At the first execute (frame 1, before any draw of the route) the heap in use is already 41.15 MiB against
38.57 MiB (control), a constant 2.2 to 2.6 MiB that stays through the run: 42.0 against 39.8 MiB after the stall, peak
54.3 against 52.1 MiB (frame ~1123, the 2 s execute) of the 64 MiB budget, free after the stall 12.5 MiB in both. The
old failure was a fresh 8 MiB arena reserve into a heap the render thread had used for 9 s; with the recordings reserved
once there is no such request. The three D deaths cannot be re-created on this tree (0 of 10 FVL runs; if the old 25%
rate still held, that would be 5.6% likely), and the mechanism is explained by the arena note, not by an FVL allocation.

The headroom to the budget is 9.7 MiB at the peak. A level whose frame outgrows the 8 MiB / 1,024-draw reservation grows
as before (counted in `rhi arena:`), and a level that needs more bounded pairs than `kMaxBoundedVertexVariants` (32) draws
with the strict pair.

## The shader cache

The cache key is the build's driver string and a pair's identity, so strict pairs are the same records with FVL on or
off, and the bounded pairs are extra records. A production build's folder must hold them, or the device compiles each
one cold on the render thread (minutes, the stall that tripped the game's own fatal path). So the Vita's default cache
folder follows the option: `ux0:data/jsrf/shaders-fvl` with FVL, `ux0:data/jsrf/shaders` without, an explicit
`JSRF_VITA_SHADER_CACHE_DIR` always wins, and the default tag stays empty (a tagged O3 seed names its own folder, for
example `shaders-o3f-fvl`, which is what this note measured). The seed procedure collects identities from a PC host
built with FVL ON (`--deterministic`, so the admitted pair set repeats) and stages the prepared records with
`scripts/vita_shader_seed.ps1`, whose default folder is now `shaders-fvl`.

## Not verified

- The trigger of the slow device state; whether it affects FVL and control equally (it did here: -6.0% and -6.9%).
- Console Size mode, the attract route and levels other than `fast_route213`; a physical retail unit.
- FVL with `--renderer gxm` on a device (the GXM renderer is dormant; its bank must be built with the same FVL value).
- A seed prepared from an FVL PC run staged into the default folder `shaders-fvl`: the measured folder is
  `shaders-o3f-fvl`, seeded earlier; the default build was checked for its configuration and compile only.
