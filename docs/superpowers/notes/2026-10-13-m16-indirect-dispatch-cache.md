# Indirect guest dispatch metadata experiments

## Target and unchanged behavior

CPU119 attributes 2.475% of PC samples to `game::recomp::call_indirect`.
The committed runtime binary-searches the sorted translation table on every
call. Monster Hunter's bounded dispatch memoization suggests testing repeated
targets, while JSRF retains its x86 CPU/register and live-override contracts.

Both private candidates cache entry metadata rather than Function values.
Every call reads the current slot, and every registration invalidates cached
metadata even if table pointer/count are reused. Misses still call the
external hook. Registration remains a quiescent operation, as the existing
unsynchronized runtime requires. No guest register, memory, stack-residue,
calling-convention, numeric, clock, pacing or renderer contract is loosened.

## TLS version: rejected

A 32-bucket, two-way cache per host thread uses emulated TLS. The probe
contains 8,942 actual dispatch addresses but synthetic functions/workloads;
it contains no game function bodies. Original-source and candidate runtimes
compile separately at -Os for Cortex-A9 with strict FP contraction disabled.

The final same-code RED passes 17,907 behavior checks and fails the local
five-percent gate. Hot/mixed totals are 3,289,179/3,915,205 us. TLS GREEN
also passes behavior but takes 3,289,733/4,132,756 us: 25.63% slower raw.
Streaming takes 1,845,171/3,828,377 us. This version is rejected.

Initial launch attempts did not produce usable test results. Diagnostic
output identifies the missing whole-archive pthread link required by xplat
for GCC's weak thread/TLS references. The final probe matches that link and
uses `sceClibPrintf` for visible output. Earlier attempts are not RED evidence.

## CPU-keyed version: private trial

Indirect calls already receive an exclusively executing `Cpu&`. A fixed
eight-context registry keys caches by that address, avoiding emulated TLS and
lookup-time allocation. Each context has 64 entries; a full registry falls
back to binary search. Owner claims use atomics, while metadata belongs to
the exclusively executing CPU. Lookup completes before invoking a callee,
so nested calls do not hold an unfinished cache operation. The public Cpu
layout and `find_function` API are unchanged. The actual ELF has 6,272 bytes
of cache BSS and a 534-byte indirect-call function; this is not a production
memory qualification or permission to increase an existing pool.

Initial and extended GREEN pass 17,911 ordinary checks. Extended GREEN adds
29,045 checks for distinct target functions, collisions, 20 CPU contexts,
registry exhaustion, full FPSCR/errno preservation, external calls, and a
negative lookup becoming present after registration.

| Local workload | Original us | Candidate us |
|---|---:|---:|
| Repeated 32-target set, initial GREEN | 2,009,375 | 545,066 |
| 90% repeated / 10% streaming, initial GREEN | 2,093,906 | 924,393 |
| Streaming, initial GREEN | 2,292,437 | 2,550,708 |
| Hot/mixed aggregate, extended GREEN | 3,425,616 | 1,932,248 |
| Streaming, extended GREEN | 1,922,747 | 2,782,326 |

Raw hot/mixed reductions are 64.19% and 43.59%. However, the identical-code
v2 control itself reports 16.75% faster and passes the raw gate. Code-placement
bias makes raw microbenchmark success insufficient for selection. Dividing
the extended ratio by that control ratio gives 32.24% lower cost, but changing
placement and cache occupancy prevents treating this adjustment as an isolated
causal gain. Streaming regresses. Actual JSRF also compiles the runtime with
its ordinary game flags, rather than this probe's -Os. No default is adopted.

## Actual CPU121

The frozen actual JSRF candidate completes normal run-for, leaves the app
absent and restores configuration with exact readback. Own-symbol CPU data
retains 488,071 samples and 1,393 resolved functions across 721.753 ms.
Indirect calls have 1.149% of samples versus CPU119's 2.475%. These are
different unpaired windows, not exclusive function timing or a clean PFT.

Three complete render scopes take 166.970/126.470/203.001 ms with 566/565/570
uploads; mean render is 165.480 ms, admission/setup 87.853 ms and passes
67.068 ms. The changed draw counts preclude a paired frame-cost claim.
Logged frame 2401 is 5.63 FPS versus CPU119's 5.61; no game gain is established.
Admission and CPU fallback remain the substantial targets.

The runner's internal capture watcher succeeds. An accidentally duplicated
external watcher fails the existing-directory check without overwriting the
trace. The retained raw file, database, native logs, report and SELF fingerprints
verify the successful capture. The Razor breakpoint monitor exit -1 is recovered;
guest exit code is not independently observed. The after-analysis frame bound
is unavailable and is retained as null, rather than inventing a frame identity.

CPU121 and the separately built GPU122 have identical cache, renderer,
worker and vitaGL archive source bodies. GPU122 reaches run-for completion
with audio active and an SGX at display frame 2460, retaining 27,269,528 bytes.
Native loading reports zero errors and warnings. Application absence, exact
configuration readback and HUD restoration are verified. Neither run reports
the named fallback guard failure. SQLite GPU export is unsupported; GUI replay
and pixels remain unverified. No simultaneous CPU/GPU capture is used.
Full image/hash/audio,
Console Size memory, wider game coverage and sustained 59.94 Hz remain open.

## Private artifacts

The five principal local packages each verify 15 files under
`Desktop/jsrf-razor/JSRF-Razor-dispatch-cache-*`. The pointer
`Desktop/jsrf-razor/Dispatch-Cache-JSRF-Captures.md` links raw CPU121/GPU122
and their own SELF/ELF, source, archive, shader cache, analyses and hashes. Sources,
address corpus, binaries, raw traces and game data remain outside the repo.
The optimization guide keeps the TLS rejection and CPU-keyed trial separate.
