# Actual JSRF scoped fallback worker priority

CPU110 and GPU111 follow the [CPU108 worker-start delay](2026-10-13-m16-fallback-workers.md)
with a temporary priority159 boost for the two existing fallback workers.
Admission retains priority160, and the renderer remains on core1 at its
original priority160. The candidate is private and is not adopted.

The boost surrounds only eligible native nonpoint fallback draws. Both workers
join before priority160 is restored on normal completion, errno replay and
exception unwind. Priority readbacks verify both transitions. Core masks,
numeric admission, packet order, floating-point rules, clocks, scratch
reclamation, memory limits, pacing and the original5% gate remain unchanged.

A control with the worker-only implementation passed packet and failure checks,
then failed the missing-boost assertion. The candidate passes928 exact packet,
source, layout, point, reason, fullFPSCR and errno checks, plus126 threshold,
special-value, errno-replay, exception and reuse checks. The tests also check
worker priority160 after every comparison and injected exception. The isolated
timed loop changes988,761us to471,350us, a52.33% reduction. This is not gameplay
qualification. RED retains its original source/SELF/ELF; its original build log
was not frozen before the subsequent rebuild. Candidate builds are warning-free.

## CPU110

The actual JSRF capture has416,093 PC samples and1,329 resolved functions over
737.38ms at333MHz. Native export diagnostics are clean. Both worker threads have
observed priorities159 and160. The capture retains its own raw trace, SELF/ELF,
source, link map, archive, cache and read-only analysis tied to capture hashes.

| Observation | CPU106 | CPU108 | CPU110 |
|---|---:|---:|---:|
| Complete execution mean | 154.50ms | 207.80ms | 218.63ms |
| Logged FPS at frame2401 | 5.76 | 4.62 | 4.59 |
| Caller fallback scope mean | 1.36ms | 2.96ms | 2.20ms |

CPU110's three complete frames take217.63/223.50/214.76ms and contain
567/566/565draw-upload markers. These differ from CPU106/108's565; separate
captures are unpaired scenes. Means of child scopes can include partial edge
frames. Inclusive prepass/setup and caller/worker fallback bars overlap and
must not be added as exclusive costs.

The15 parallel fallback calls have worker-start offsets at most0.71ms. Their
mean work scopes are1.27ms on core0 and1.39ms on core2. The worst caller fallback
lasts41.15ms, with39.20ms after the last worker marker; the owner is recorded
scheduled for only0.328ms during that tail. Other long tails are31.90/30.39ms.
This supports caller scheduling after worker completion as the next target;
the interval also includes marker epilogues, publication, joins and owner work,
so it is not an exact semaphore wake-latency measurement.

Recorded game occupancy on cores0/1/2 is54.35/75.03/42.14%. Missing scheduler
events and profiler overhead limit utilization conclusions. Domain proof is
7.90% of samples, native input admission7.54%, store32 6.24% and kernel119 2.16%.
These are PC samples, not timed invocations or per-thread function costs.

## Decision and follow-up

The separate audio-active GPU111 run captures display2460 in a27,281,452-byte
SGX. Native loading reports zero data errors and warnings. Unsupported SQLite
GPU export is recorded separately; GUI replay and pixels remain unverified.
Both runs reach run-for, leave the owned application absent and restore
configuration exactly. GPU111 restores HUD settings; CPU110's monitor
breakpoint exit is recovered from the final game log. Guest exit code is not
independently observed. Manifests verify394 CPU and626 GPU files, plus the
original control and candidate probes. Frozen CPU/GPU candidate sources match.

Worker-only priority changes do not establish an actual game gain. Keep this
candidate out of defaults. A follow-up control tests priority159 for the caller
as well as workers only during joined fallback, then restores the caller's
original priority and worker160 before returning to admission. The existing
packet/FPSCR/errno, exception, lifetime, reuse and priority-restoration tests
remain mandatory before running that candidate in JSRF.

That caller-plus-worker follow-up passes928+126 local checks, including caller
priority restoration, and reduces the isolated loop991,246us to478,411us
(51.74%). However, actual CPU112 exits with monitor code3 before frame2401,
after about122.76s of execution. No CPU capture is produced. The owned app is
absent and configuration readback is exact;251 files preserve its own
SELF/ELF, source, build and failure logs. Frozen GPU113 is not run. The exact
fatal branch is still unknown, so this candidate remains rejected. A separate
diagnostic build adds named fatal branches and expected/observed priority
values, retaining all guards and numeric/scheduling decisions. It requests an
earlier frame2161 CPU capture to investigate the failure.

Raw traces and exact symbols are linked from Desktop
`jsrf-razor/Scoped-Fallback-JSRF-Captures.md`. Existing preferred CPU92/GPU93,
scanner CPU98/GPU99, overlap CPU106/GPU107 and fallback CPU108/GPU109 stay
available. These short captures do not qualify protected scenes, pixels,
correctness hashes, audio reference, production memory or sustained60FPS.
