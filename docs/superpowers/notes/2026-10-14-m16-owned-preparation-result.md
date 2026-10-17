# Owned geometry preparation and native producer selection

## Preparation201: rejected on Cortex-A9

The private prototype captures each unique raw NV geometry range once. Exact
layout/size/byte equality lets later draws share frame-owned bytes and integer
bounds. Every draw still performs its original constant-dependent interval proof,
normalization and retries. No complete proof result or guest address authorizes reuse.

Actual JSRF runs the comparison before guest allocation, then continues with the
public serial VitaGL renderer. All 8,928 verdict/reason, required numeric-state,
errno and captured-byte comparisons pass. Producer capture also passes full
numeric-word/errno checks. Probe core1 affinity and incoming numeric state restore
pass. No workers, heap/queue/stack/clock limit changes or renderer integration.

| Cortex-A9, six alternating pairs, six frame passes per member | Original us | Candidate us | Saving |
|---|---:|---:|---:|
|2251 identical-code control | 3,889,865 | 3,880,939 | 0.2295% |
|2251 capture/preparation/proof | 3,891,605 | 4,990,982 | -28.2500% |
|2851 identical-code control | 407,778 | 406,581 | 0.2935% |
|2851 capture/preparation/proof | 407,138 | 663,301 | -62.9180% |

2251 removes 505,340 duplicate raw bytes but still performs 254 cold scans versus
193 receipt hits, with preparation and lookup costs included.2851 removes 30,240
bytes with zero receipt hits: its seven prepared receipts save no proof scan.
Final raw/receipt/metadata storage fits the original retained raw-byte charge;
transient production heap parity is unqualified. Host timing also regresses.
The first group-only version and whole-range-capable version remain separately
recorded. No lookup retuning or renderer adoption follows.

These are historical retained inputs, not current producer provenance or a game
FPS saving. The probe completes in 28.070778 seconds within its existing 40-second
limit, releases fixtures, and the unchanged renderer finishes its 60-second route.
App absence and exact configuration restoration pass. A later maximum-buffer PC
request arrives after process exit and fails before capture; no201 CPU trace is
claimed. Own SELF/ELF, sources, timings and closure evidence remain under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v201-20261014`.

## Writers202: real boundary, recurring cost unproven

Read-only original-XBE evidence identifies0x0015B0B0 and helper0x0015B050 as an
actual producer: six ordered32-bit stores pack24 bytes per vertex, followed by an
exact2*index-count byte copy. Position formats select source-normal offsets12,
16 or20. This is packing, not CPU skinning. Replacing the whole loop could remove
per-vertex translated dispatch. Escaped vertex/index aliases and handles still
prevent assuming immutable content between frames.

Exact native symbol/range checks find zero observed PCs for those two functions
and draw callback0x0015B240 in197 firstPC,194 livePC and checked185/186 windows.
Sampling absence is not zero invocations or proof of load-only behavior. It gives
no current recurring high-cost evidence, so the rewrite is deferred.

## Hierarchy204: observed, small direct share

Later [actual297 game-thread region timing](2026-10-15-m16-game-thread-costs.md)
measures the parent0x0005F0F0 family:322complete calls and66.991ms recorded
scheduled overlap out of650.688ms for the game thread, about10.30% in that
window. This includes traversal/math/handlers and is separate from the direct
PC shares below. Internal ownership of that cost still needs to be split.

The selected model/animation traversal0x0005E9B0 has993 PCs/0.2486% of process
samples in197 and566/0.1450% in194. Different windows do not establish a speed
comparison. This cdecl three-argument traversal reads animation channels,
pushes/transforms/stores each node's64-byte matrix, invokes a handler, visits
children recursively, pops, then follows siblings. Its existing matrix/lerp
helpers are already native. Handler effects, pose ownership and complete guest
CPU/stack residue require preservation before replacing the traversal.

Inclusive matrix/adapter/handler cost is not attributed by these PC captures;
generic dispatch samples cannot all be assigned to this function. No dominant
translated geometry producer is established, and the small direct share does
not qualify a large frame-time opportunity. No rewrite or matrix cache is adopted.

## Constant view207: mixed result, no broad adoption

Capture/receipt201 is closed. Private207 removes the repeated6KiB interval
constant table using already-owned shader bindings and values. Generic interval
arithmetic, relative/unbound-register semantics, constant-first rejection,
128-vertex groups, small-draw retries and original effects remain unchanged.
The view references existing vectors and allocates no cache or metadata.
All8,928 host and Cortex-A9 verdict/reason/required numeric-state/errno comparisons
pass; source immutability and constant-view bit parity pass. The established
renderer contract excludes only NZCV. Incoming full numeric state/errno and
owner affinity restore pass; the finite probe takes23.468758seconds.

| A9, six alternating pairs, six frame passes per member | Original us | Candidate us | Saving |
|---|---:|---:|---:|
|2251 identical-code control|3,463,481|3,457,291|0.1787%|
|2251 complete helper|3,464,794|3,395,666|1.9952%|
|2851 identical-code control|387,784|388,322|-0.1387%|
|2851 complete helper|388,906|408,086|-4.9318%|

The smaller saving is eligible evidence, rather than rejected by a5% threshold.
The other workload regresses, so broad adoption fails.2851 has18 relative programs
with all192 constant bindings;2251 has a mixed population. The census does not
isolate per-shader gains or authorize a guessed selection threshold. No lookup
retuning, renderer integration or game FPS improvement is claimed. Shared208
restores the unchanged serial renderer, warning-free; this is build-only evidence.

Actual JSRF subsequently reaches its route time limit. The monitor exits-1 on
Razor's software breakpoint, with game run-for completion, app absence and exact
configuration restoration. Own maximum-buffer PC500ms/PFT50ms captures are retained
under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v207-20261014`. They profile
the unchanged serial renderer after qualification. Installed Occam3.60 has no
configurable CPU sample-rate option. PFT retains83 named timed records/30 names,
a frequency warning and18 loader errors/dropped graphs: partial hierarchy only.

PC has209,276 samples,193,536 unresolved(92.48%). Those low addresses are present
in the vendor HitCount table and outside every recorded TM module segment.
Strict SELF/runtime fingerprint/segment checks pass; no guessed base addition,
sample renormalization or renderer cost assignment is applied. PC-first/PFT-last
therefore does not by itself prevent the196 symptom. This window's small set of
known functions cannot select the largest optimization. Native address transport
and fresh capture-state discrimination remain required.

## GPU205: native correlation passes in the early phase

GPU phase205 uses frozen184, public VitaGL profiling and group45/high rate/high
size with an earlier HUD trace stop240. It is now closed and passes native
required-metric and final correlation gates, with one process and five complete
frames. The recorded152.908ms window retains1,000,000 samples/second in the high
96MiB ring. Host frame identity is not assumed. GUI/replay, individual draw timing
and representativeness of the later slow phase remain unverified.

Native-equivalent sampled activity across the whole window is5.361ms with any
GPU core processing vertices and50.312ms processing fragments; their overlapping
union is53.026ms/34.68%. These are processing-activity durations, not total GPU
busy time or per-frame/per-draw costs. Do not divide them by the five complete
frames: window edges can contain partial jobs. GPU core metrics0–3 are unrelated
to the application's CPU-core0–2 affinity policy. The raw PMON, exact SELF/ELF,
associations and native qualification are linked from the Desktop Razor index.
The earlier phase supplies usable high/high native correlation; it does not prove
the cause of the later189/192 failures or an optimization gain.

## Dense actual JSRF214 changes the next-work ranking

Cold CPU-only209 still exports74.27% unresolved low PCs; reboot/PC-first is
insufficient. Existing public CPU scopes are enabled in frozen211, with no
renderer algorithm, shader, driver or memory-budget change. Its first capture
qualifies marker ownership but catches only three draws per early startup
frame; those timings cannot rank the dense scene. Decoder210 passes six tests
and405 interpreted vectors, but has no captured-record-to-HitCount binding and
authorizes no address correction.

Private input route213 moves START retries earlier, preserves the original
script and verifies its own device readback. It reaches the dense scene before
frame1321, but its old2251 capture trigger misses the live window; no trace is
substituted. Corrected214 repeats the exact211 executable and input route,
captures after1321, and closes successfully. Run-for completion, app absence,
exact config readback and HUD restoration pass. The monitor's Razor software
breakpoint exit remains recorded. No guest exit-code observation is invented.

CPU214 requests1000ms/max buffer and records1068.363ms,749336 samples with71876
unresolved(9.59%). Strict own SELF/runtime identity remains required. No rebase
or known-samples-only denominator is applied. This fresh usable window does
not repair or explain older low-address captures.

Four containment tests pass. Five complete frame-execute scopes contain579,
578,578,577,577 draws; each contains242 admissions and17 CPU fallbacks. A
same-owner child must lie fully inside its frame interval; crossing children
and overlapping parents are rejected. No host frame number is inferred.

| Stage, contained in the same five complete frames | Mean inclusive wall ms/frame |
|---|---:|
| Entire execute |185.700|
| Vertex admission |78.599|
| CPU vertex fallback |26.391|
| Draw-buffer uploads |21.644|
| Frame validation |11.118|
| Draw submission |10.581|
| Fixed uniforms |5.336|
| Native uniforms |4.002|
| Present |0.546|
| vitaGL swap/GPU waits, inside present |0.224|

These scopes include capture/marker overhead, waits and preemption. Nested
scopes are not summed into exclusive cost. GPU work can overlap CPU work;
short present waits do not establish individual GPU draw durations. They do
establish that admission is the first CPU target here, ahead of more thread
placement or setter work. Native fallback and upload work follow it. No
production frame-rate saving or60FPS qualification follows from profiling.

Private215's lazy16-row constant summaries have now completed host checks
and Cortex-A9 trial217, with a mixed result and no adoption. The complete-helper
comparison includes setup, first builds, hits/misses, groups and retries under
the unchanged numeric/fallback contract. It is different from201's geometry
receipt,207's sparse lookup and the rejected native proof. Details follow below.

Raw CPU214, exact symbols, native export, containment results and hashes are
retained under `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v214-20261014`.
The earlier-input route uses120seconds instead of the historical280-second
route; input timing and phase changes exclude direct FPS comparison.

GPU212 additionally passes16 tests and extracts five native GPU205 frame
boundary intervals:16.733,41.809,8.556,16.331,42.798ms. Adjacent native endpoints
and Razor's same-model clock conversion establish these durations. They include
gaps; per-draw cost, scene/job ownership, CPU214 frame pairing and GUI/replay
remain unqualified. The raw PMON stays in205; the separate212 evidence package
references it without duplicating100MiB.


## Constant blocks215/217: mixed Cortex-A9 result, no adoption

Private215 replaces repeated relative constant-range unions with lazy16-row
summaries local to one immutable draw. Ascending first-on-tie folds, signed-zero
bits, partial-row folds and nonrelative reads retain their original behavior.
Summary eligibility relies on the complete helper's existing classification of
all bound constants as finite normal/signed zero with magnitude at most2^62;
unclassified standalone tables use the unchanged generic path. No numeric
contract, fallback policy, persistent cache, memory or thread-stack limit changes.

The terminal host report records18,912 complete-helper and84,736 evaluator
comparisons passing, including verdict/reason/errno, full MXCSR and x87 state,
source immutability, rounding/FZ modes and both RCC policies. Final host
complete-helper savings are8.826% for2251 and14.161% for2851. These are host
measurements, not Vita or whole-game gains. Diagnostic-only counts remove53,840
and13,616 dense row visits respectively; counters are absent from timed objects.

Actual JSRF217 runs the candidate only in a finite preboot comparison; ordinary
rendering uses the unchanged public serial renderer. All8,928 verdict/reason,
required numeric-state/errno comparisons and query parity pass. The established
contract excludes NZCV only. Full incoming owner state and affinity restore pass;
the probe completes in23.376620seconds.

| Cortex-A9, six alternating pairs, six complete frame passes per member | Original us | Candidate us | Saving |
|---|---:|---:|---:|
|2251 identical-code control|3,450,727|3,450,053|+0.019532%|
|2251 complete helper|3,450,869|3,463,972|-0.379701%|
|2851 identical-code control|387,778|387,537|+0.062149%|
|2851 complete helper|387,527|354,557|+8.507794%|

The heavier retained workload is slightly slower while the smaller one improves.
Fewer unions and host gains do not establish a dense-scene game improvement.
There is no broad adoption, guessed shader-family threshold or game FPS claim.
The trial performs no CPU/GPU capture. The game reaches its30-second route
limit; app absence and exact configuration/HUD restoration pass. Run-for
completion does not establish an observed guest exit code.

Existing A9 stack-check outputs contain four successful, warning-free compile
records. The complete helper's static frame is8088 bytes original and8472 bytes
candidate (+384); the evaluator is1152 versus1024 bytes, with a separate256-byte
candidate source-fetch lambda frame. Nested callees and recursive parent frames
must be included when assessing stack use; sizeof scratch alone is insufficient.
The scratch itself is388 bytes. Host frames differ (helper8096 to8496, evaluator
1376 to1392, new query144 bytes) and do not substitute for these A9 outputs.
No thread-stack budget was increased.

Evidence: `P/native-proof215-v1/REPORT.md`,
`P/constant-blocks217-v1/stack-check/completion.json` and its `.su`/compile logs,
and `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v217-20261014/relative-blocks-result.json`.
Here `P` is `C:/Users/jaylo/AppData/Local/Temp/jsrf-m16-profile-20261010`.
The217 package retains its own exact SELF/ELF and frozen source identity.

## Audit216 and restoration218: bounded conclusions

`P/renderer-effects216-v1/REPORT.md` exists despite the capacity-error handoff.
It is a bounded static source/disassembly audit recommending consideration of a
private, nontrapping, renderer-only certificate experiment with narrower final
cumulative-status/errno parity. It preserves controls, decisions/reasons, fallback,
outputs and ownership, and excludes guest preliminary proof and other callers.
Opaque SDK behavior and indirect readers remain explicit gaps. This recommendation
changes neither the current numeric contract nor production code, and does not
establish a completed whole-branch review, candidate qualification or speedup.
Main's current work is local certificate research; no such result is claimed here.

This historical216/218 boundary is superseded for private certificate experiments
by the [219–223 follow-up](2026-10-14-m16-renderer-certificate-trial.md#corrected-v5-independent-tests-and-actual-vita222).
Actual222 passes19,360 semantic/control/source checks but remains mixed on A9
(-2.620592% heavy2251,+16.292479%2851).128 whole-environment/errno difference
cases lack individual raw values, so full numeric qualification remains open.
The private-only exception leaves the public contract and renderer unchanged.
Shared223 is restored in11 warning-free steps. Coarse preparation reuse224 is
an opportunity census, not an adopted cache or game FPS result.

`P/post-blocks218-v1/restoration-proof.json` records terminal exit0 and
`RESTORED_MARKER_FREE_PUBLIC_SERIAL_BUILD_ONLY`. Its existing log has12 build
steps and no warnings. Public admission source SHA256 is
`1838d89e6da129ef2dbdd5393b8fb833035f0afb42263ee8bfb74ea20c454ef1`;
serial renderer SHA256 is
`32668813f694ed2e732744c6996c7430bbdab2a2481fa95415dd5a19c836473a`.
No217 probe is linked and no218 device run was performed. This restores the
marker-free shared build and establishes no device performance result. All
associated device and main build/run/capture sessions are terminal. Stable60FPS
remains unachieved.
