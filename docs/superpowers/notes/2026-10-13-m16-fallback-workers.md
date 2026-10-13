# Actual JSRF native fallback worker trial

CPU108 and GPU109 test splitting large native CPU vertex fallback draws over
the existing admission workers on cores 0 and 2, with the renderer on core 1.
The local kernel test passes, but the actual JSRF CPU capture regresses. The
candidate remains private and is not adopted into the public runtime.

## Contract and device checks

Only nonpoint draws with a native kernel, at least 256 vertices and no
EXP/LOG/LIT instructions use the parallel path. This is a scheduling gate;
numeric admission is unchanged. Other draws retain their serial path.
Contiguous thirds split at 32-vertex batch boundaries. Constants are populated
once and shared read-only; each part has private input/output/workspace scratch
and writes a disjoint output range reserved before publication. Both workers
join before appending indices, returning or unwinding. No job survives the draw.

Worker jobs preserve their FPSCR. Successful fallback combines cumulative
status bits, taking NZCV from the last contiguous part. The private test checks
the full caller FPSCR, not just controls. Worker and caller errno slots are
verified distinct on the device. If any part changes errno, the owner restores
entry state and reruns the complete draw in its original serial order after
joining. Points and transcendental programs retain their existing serial path.

A missing-dispatch control failed after its packet comparisons. The candidate
passed 928 exact packet/layout/index/point/reason/source/FPSCR/errno checks
across 29 captured draws, four packings, points, tails, unaligned input and both
FZ settings. Another 126 checks cover thresholds, signed zero, subnormals,
finite extremes, infinities, quiet/signaling NaNs, forced errno replay, owner
and worker exceptions, no output writes after unwind and subsequent reuse.

The isolated timed loop reduced 986,786 us to 398,408 us (59.63%). The expanded
test reduced 988,196 us to 398,411 us (59.68%). Both pass the original 5% gate.
These are packet replay timings, not game performance. Probe and actual game
builds are warning-free. An overlapped initial probe build was discarded;
the reported initial candidate comes from the subsequent sequential rebuild.

## Actual JSRF CPU evidence

CPU108 records 342,046 PC samples, 1,311 resolved functions and clean native
export diagnostics. It retains its own SELF/ELF, raw trace, SQLite database,
sources, link map, vitaGL archive and shader cache. Its observed worker
priorities are 160; affinity readbacks and errno addresses are in the game log.

| Scope or pacing observation | Previous CPU106 | Fallback CPU108 |
|---|---:|---:|
| Complete captured frame executions | 3 | 2 |
| Mean complete execution wall time | 154.50 ms | 207.80 ms |
| Admission/setup prepass mean | 67.78 ms | 78.53 ms |
| CPU fallback scope mean | 1.36 ms | 2.96 ms |
| Logged FPS at frame 2401 | 5.76 | 4.62 |

The two complete CPU108 frames take 203.91 and 211.69 ms. Each contains 565
draw-upload markers, as do the three complete CPU106 frames. Child bars are
counted only within complete same-owner frames. Equal counts do not prove
identical input bytes or scenes. Aggregate scope means can include child bars
from partial edge frames. The prepass includes setup, and worker fallback
scopes overlap the caller fallback; neither should be summed as exclusive cost.

Both workers execute 15 complete fallback scopes in the short capture. Their
mean scope wall times are 1.31 and 1.42 ms, close to their recorded scheduled
times. The longest caller fallback lasts 55.12 ms: core0 enters its worker
scope 9.54 ms after the caller, and core2 enters 53.84 ms after it, then spends
1.20 ms working. The caller finishes 0.075 ms after the last worker marker.
Another 33.04 ms fallback has a core0 worker entering at 31.82 ms and doing
1.14 ms of work. These markers support delayed worker starts as the next
scheduling target. They do not measure kernel semaphore wake latency or
identify every cause of the delay.

Recorded game occupancy is 42.78%, 67.32% and 59.13% on cores 0, 1 and 2.
Sampling, missing scheduler events and capture overhead limit this observation.
The domain proof remains 7.10% of all samples, native input admission 6.46%,
store32 6.92% and native kernel119 2.62%; PC samples are not timed call counts.

## GPU trace and decision

The separate audio-active GPU109 run captures display frame 2460. Its SGX is
27,227,564 bytes and loads with zero native data errors or warnings. SQLite
export of this GPU model is unsupported and is recorded separately. GUI
replay and rendered pixels remain unverified. The actual candidate and
renderer sources match those frozen with CPU108.

Both runs reach run-for, leave the device application absent and restore
configuration exactly; GPU109 also restores HUD settings. CPU108's monitor
breakpoint exit is recovered from the final game log. The guest exit code is
not independently observed. Desktop `jsrf-razor/Fallback-JSRF-Captures.md`
links both raw captures and their own symbols; manifests verify 393 CPU and
625 GPU files, plus the controls and expanded probe. Preferred CPU92/GPU93,
scanner CPU98/GPU99 and overlap CPU106/GPU107 pointers remain unchanged.

Do not adopt this candidate from its local loop gain. The next private trial
will test a temporary worker priority boost limited to eligible fallback jobs,
restoring priority160 before returning to admission. Earlier global admission
priority159 regressed and provides no qualification for this scoped change.
Numeric, pacing, clocks, memory limits, scratch reclamation and the 5% gate
remain unchanged. Protected scenes, images, hashes, audio reference,
production memory and sustained frame-time qualification remain open.
