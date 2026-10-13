# Actual JSRF admission and renderer setup overlap

CPU106 and GPU107 test CPU admission running concurrently with independent
renderer setup in actual JSRF on the devkit, using vitaGL/GLES2. CPU104's
upload-view implementation remains the starting point. The new private
candidate changes scheduling; numeric guards and renderer outputs remain
subject to the original qualification gates. The public runtime is unchanged.

## Joined lifetime

The existing persistent admission workers run on cores 0 and 2 at priority
160. The renderer remains on core 1. The joined admission function gains an
optional owner-work callback. It starts the workers, runs texture setup and
the original frame upload on the owner, then lets the owner claim remaining
draws and joins both workers before consuming verdicts or drawing.

The frame and its vertex snapshots remain immutable. Workers write disjoint
verdict slots and call no GL or guest functions. Only the owner changes
renderer resources. The callback executes inside the existing stack-job
lifetime: exceptions join both workers before unwinding, and a normal setup
error is returned only after admission has finished. Small serial frames also
execute the callback exactly once. No job escapes into the next frame.

Workers retain the original FPSCR save/restore behavior. A callback changing
FPSCR controls would give the owner and workers different numeric modes; the
trial rejects that change, restores the entry state and joins before throwing.
The control mask is 0x07c09f00, as in the existing device qualification checks.
Status flags alone do not trigger this check. Neither clocks, priorities,
affinity masks, scratch-pool capacity/reclamation nor pacing limits change.

## Device tests

A missing-callback control failed the callback-count assertion. The candidate
passed 46 verdict/reason/source checks over the existing 29 captured draws,
both FZ settings and both reciprocal policies. Another 13 checks cover worker
progress while the callback is active, callback count at serial/parallel
thresholds, setup exceptions, a changed FPSCR control, normal error-style
return, completion before unwind and subsequent pool reuse. Existing owner
and worker exception cases also pass. These are local replay checks, not
whole-game image/hash/audio or performance qualification.

An initial standalone probe link failed on profiling symbols. The probe
disables marker emission; actual JSRF retains the original Razor markers.
The initial failure, failing control, corrected source, own SELF/ELF and logs
are retained. Corrected probe and actual JSRF builds are warning-free.

## CPU106 evidence

CPU106's own-symbol capture contains 485,080 PC samples and 1,352 resolved
functions, over 669.7 ms at 333 MHz. Three complete renderer scopes have mean
wall time 154.498 ms, versus CPU104's 188.417 and scanner CPU98's 162.201 ms.
Frame 2401 logs 5.76 FPS versus 5.46 and 6.00 respectively. The lower captured
mean is encouraging scheduling evidence, not a sustained gameplay FPS gain.

The prepass now includes setup. Its 67.784 ms cannot be compared as exclusive
admission cost with CPU104's 81.768 ms. Upload is a nested scope, not another
duration to add to that prepass. Independent host analysis binds each child
marker to a complete same-owner frame and intersects both owners' scheduling
with worker/upload scopes. Unioning both workers avoids double counting.

| Complete CPU106 frame in capture order | Wall ms | Upload scopes ms | Scheduled worker/upload overlap ms |
|---|---:|---:|---:|
| 1 | 146.108 | 19.685 | 16.632 |
| 2 | 161.355 | 21.081 | 17.951 |
| 3 | 156.031 | 20.468 | 6.398 |

CPU98, CPU104 and CPU106 each contain 565 draw-upload markers inside every
complete frame. Earlier aggregate counts also included complete child bars
in incomplete edge frames. CPU104 has zero scheduled worker/upload overlap.
The host analysis first failed its stub, then passed tests for complete-frame
containment, owner identity, partial children, parallel overlap union and
invalid parent intervals. Missing scheduling can undercount overlap. Frame
ordinal is local to the capture, not a guest frame ID; equal draw counts do
not establish protected scene or vertex-byte identity.

Recorded game occupancy is 55.33%, 82.96% and 81.57% on cores 0, 1 and 2.
Capture overhead affects it. Shader binding/domain admission still occupies
17.11% of PC samples, and CPU fallback work remains measurable. No stable
60 FPS, full reference images/hashes/audio or production memory proof exists.

## GPU107 and artifacts

The audio-active GPU run captures display frame 2460. Its SGX is 27,231,788
bytes and Razor's native loader reports zero data errors and warnings.
SQLite export is unsupported separately. GUI replay and pixels remain
unverified. CPU/GPU candidate bodies match; each owns its exact SELF/ELF,
sources, vitaGL archive, shader cache and raw trace.

Both runs reached `run-for elapsed`, their owned apps were absent, and device
configuration was restored and read back exactly. GPU HUD settings were
restored too. CPU's monitor breakpoint exit was recovered using these
completion checks; its guest exit code was not observed.

Desktop/jsrf-razor/Overlap-JSRF-Captures.md links raw traces, symbols,
complete-frame analysis and qualification. Preferred CPU92/GPU93 and scanner
CPU98/GPU99 remain available. No default or milestone gate is promoted.

The next experiment can reuse the now-idle workers for large CPU vertex
fallback batches, with storage reserved before splitting and disjoint output
spans. It must join before append/recycle, preserve exact output and point
error ordering, and account for caller FPSCR/errno effects. Existing numeric
and 5% gates remain binding; native-kernel eligibility and a serial path for
unqualified cases must be established before running that candidate in JSRF.
