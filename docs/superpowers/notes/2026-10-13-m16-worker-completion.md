# Worker priority restoration before completion

## Reason and contract

GPU118 identified a failed post-join worker-priority assertion: expected 160,
observed 159. The exact kernel cause remains unknown. The earlier CPU112
exit 3 also remains unattributed. Neither failure justifies relaxing readback.

The private fallback candidate now restores and verifies priority 160 on each
worker before publishing completion and signaling the owner. The owner still
joins both workers, checks their priorities and restores its original priority.
This moves restoration into the worker's completion protocol. Admission stays
at priority 160; the admission boost in CPU117 did not establish a game gain.

Renderer core 1, blocking workers on cores 0/2, immutable input, disjoint
whole-32-vertex batches, independent scratch and the 256-vertex threshold
remain. Full FPSCR/errno behavior, kernel eligibility, numeric domains,
ownership, failure recovery, clocks, memory and pacing limits remain intact.
Only eligible nonpoint native CPU fallback uses the scoped priority boost.

## Local verification

RED passes the existing packet and extended checks, then fails the new
assertion that restoration precedes completion publication. GREEN passes
928 packet/layout/index/reason/source/FP checks and 126 extended checks,
including threshold cases, special values, owner/worker failures and reuse.
Its 606 parallel dispatches verify 1,212 worker self-restorations exactly.

Serial 989,574 us versus candidate 474,657 us is a 52.03% reduction in the
combined parallel-fallback workload. It is not an isolated restoration gain.
The warning-free local packages retain 20/21 hashed files respectively.
An identical generated kernel object is reused after source and macro checks;
the changed orchestration and tests compile separately. This shortens builds
without treating a stale candidate object as a new implementation.

## Actual JSRF CPU119 and GPU120

CPU119 retains 375,368 PC samples and 1,354 resolved functions across
584.056 ms at the recorded 333 MHz. Two complete same-owner render scopes
take 173.705/184.615 ms, each with 565 draw uploads. Mean render time is
179.160 ms, admission/setup 96.808 ms and passes 71.487 ms. Fifteen parallel
fallbacks have a maximum parent scope of 2.792 ms and maximum tail after the
last worker marker of 0.321 ms. Logged frame 2401 reports 5.61 FPS; CPU116's
5.57 FPS is a separate unpaired observation, not evidence of a net gain.

GPU120 uses the same candidate and renderer bodies and retains an
audio-active display-frame-2460 SGX capture of 27,231,788 bytes. Native
loading reports zero errors and warnings. SQLite export is unsupported;
GUI replay and rendered-pixel correctness remain unverified.

Both actual runs reach normal run-for completion without the named fallback
guard failure. Application absence and exact configuration restoration are
verified; GPU HUD settings are restored. The CPU software-breakpoint monitor
exit -1 is recovered. Guest process exit codes are not independently observed.
These runs support the completion-order candidate; they do not establish the
kernel cause, a fix for CPU112, or production qualification.

## Artifacts and limits

`Desktop/jsrf-razor/Worker-Completion-JSRF-Captures.md` links both raw traces,
their own SELF/ELF, source, vitaGL archive, shader cache and analysis. CPU119
and GPU120 package hashes verify 391/621 files. Earlier preferred CPU92/GPU93
and scanner CPU98/GPU99 remain available.

PC samples and inclusive user scopes are not exclusive function cost or a
clean timed PFT timeline. Image/hash/audio, Console Size memory, broader game
coverage and sustained frame-rate gates remain open. The candidate is private;
there is no default adoption or stable-60-FPS claim.
