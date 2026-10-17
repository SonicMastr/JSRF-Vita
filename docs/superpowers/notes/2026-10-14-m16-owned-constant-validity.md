# M16 owned constant validity255

Status: candidate retained for further trials after host qualification and
actual JSRF candidate/original-control CPU runs. Full A9 numerical/image
qualification and milestone adoption remain open.

## Work removed and ownership

The [end-to-end investigation](2026-10-14-m16-admission-investigation.md)
measures 10.400 ms/frame median in repeated bound-constant checks. That is a
diagnostic category, not the saving promised by this change.

`VertexConstantRegisters` owns the 192 float4 values and tracks unsupported rows
when written. Only checked writes mutate them; all views are const. Its exact
integer predicate accepts signed zero and magnitudes from minimum normal through
2^62, inclusive. It does not evaluate signaling NaNs or depend on producer FZ.
The D3D setter and both viewport rows use this writer. The CPU interpreter still
reads the same original values.

Each draw copies bound values and their supported property into its immutable
snapshot. Relative shaders use the maintained whole-bank count; sparse shaders
query only their selected rows. Later writes, repairs, reset or bank destruction
cannot alter an older draw. Admission consumes that property instead of scanning
all bound lanes again. The raw-array snapshot API derives the same property
while copying, without a caller-supplied trusted flag.

Binding sets, first-rejection order/reasons, input scans, range propagation,
refinement and CPU fallback remain unchanged. Exceptional values are preserved,
not sanitized. This does not fix P0 false fallbacks or eliminate the dominant
interval proof. Added write-time work must be measured alongside the consumer.

## Qualification

The test-first register/snapshot cases cover boundary representations, all lanes,
row-word boundaries, copies/reset, overlapping writes, sparse/full bindings,
repair and immutable snapshot data. Targeted project tests pass 50 cases and
35,137 assertions; the Vita build completes 178 steps without warnings.

The complete original helper and candidate match on 312,064 host comparisons:
1,963 retained actual draws from eight frames on raw and bank paths plus edge
fixtures, 32 numeric seeds and both RCC policies. Verdicts, exact reasons, source
bytes, full MXCSR/x87 control/status and errno have zero required differences.
Another 15,168 factory checks validate writer/copy/snapshot effects. Source hashes
and the unchanged domain implementation are retained. No A9 numerical execution
campaign or new CPU-fallback qualification is asserted.

Static disassembly of the actual251/255 A9 viewport function matches the same
binary32 arithmetic dependencies. Added classification is integer-only; no added
FP comparison, FPSCR access or rounding step was found. Instruction scheduling
differs. This is static evidence under the documented masked-exception contract,
not device numerical differential execution.

## Actual JSRF trial and limits

TMServer/host0 run255 uses normal scheduling, fast-route213, the same warm
snapshot, CPU scopes and the existing185/186 shader/native policies. It reaches
the150-second duration. The software-breakpoint monitor returns-1; duration and
application absence are verified. Original options and HUD configuration are
restored, including options readback. Guest exit status is not observed.

Maximum-buffer PC1000ms and PFT100ms captures retain matching SELF/ELF and reports.
PC has816,381 process samples,1,460 resolved functions and178,461 module-only
samples. PFT has6,184 named timed records/621 names, one warning and15 native
loader errors. **PFT remains limited, not clean; GUI opening is unverified.**

The first contained-scope comparison uses five candidate versus six original251
complete frames. Admission median is75.501 versus80.731ms; renderer execute is
182.276 versus184.884ms. Producer preparation mean per complete call is0.04057
versus0.03971ms. These inclusive categories cannot be added.

This is not a causal gain measurement:251 contains observer hooks, host frames
are unpaired, and populations differ (candidate242–243 admission/19 fallback
calls per frame versus242/17). Different whole-capture lengths also prevent
comparing raw process CPU totals. An original path without component observers
was required. No FPS or adoption claim follows from those preliminary numbers.

## Original control256

Control256 restores the six pre255 writer/snapshot/admission files privately.
The original RHI files match the frozen252 oracle; D3D files are the exact
pre255 HEAD versions, with reverse diffs retained. All25 D3D translation units
and23 local headers share the old StateBlock ABI. All compiler commands put
the private RHI mirror first; a poison header rejects accidental use of the
candidate register bank. Public candidate files remain byte-identical to their
frozen manifest. The319-step control build is warning-free.

The control uses the same libraries, shader policy, route/readback, snapshot,
SFO,150-second duration, CPU scopes, maximum capture buffers and no component251
observers. Both runs close with verified duration/app absence and restored
options. The256 PC capture has859,507 samples and six complete renderer frames;
255 has five. PFT256 has6,627 named records/603 names, one warning and15 native
loader errors and remains limited.

| Complete-frame inclusive scope | Original256 median ms | Candidate255 median ms |
|---|---:|---:|
| Vertex admission | 81.192806 | 75.500919 |
| Complete renderer execute | 188.137595 | 182.276243 |
| CPU fallback | 28.296905 | 27.840342 |
| Draw buffer uploads | 21.677369 | 21.707342 |

The observed admission reduction is5.691887ms (7.01%); execute is5.861351ms
(3.12%). These rows overlap and must not be added. Producer preparation mean
is39.822489 versus40.571891us per complete call: an increase of0.749402us.
Its marker includes viewport writes/snapshot creation but does not time the
separate D3D constant setter. Direct setter PC share rises0.0244% to0.2092%;
sample shares are not an elapsed charge to subtract from execute.

Recorded game residence in the independent complete-execute clock windows is
2560.659757 core-ms/1138.304847ms wall (control), versus2040.750441/919.842396
(candidate), summing cores0..2. That includes concurrent producer/game work;
it is not exclusive renderer CPU time or paired gameplay work. Raw totals have
different lengths and must not be compared as equal workloads.

Both have19 fallback calls/frame. Admission populations are243 versus242–243;
draw/upload populations580–581. Configuration is matched, but exact host
frames, program/vertex populations and gameplay work are not paired. Capture
overhead and symbol/inlining differences remain. The result supports retaining
this candidate for subsequent trials as a CPU-cost improvement; it does not
establish a causal production FPS gain, full A9 numeric/image parity or final
renderer adoption. No blanket5% veto is used for the smaller execute change.

`agent-metadata/compare256` validates frozen/source/binary pins, loaded symbols,
trial settings, route readbacks and both run closures. Nine analysis tests pass.
It preserves the earlier251 comparison and retains every complete scope and
producer/scheduler population rather than assigning them to invented host frames.

Desktop packages `JSRF-Razor-GLES2-owned-constants-v255-20261014` and
`JSRF-Razor-GLES2-original-control-v256-20261014` under
`jsrf-razor` contains CPU captures, matching binaries, qualification/source
records and a verified checksum manifest. The desktop capture index links it.
Existing valid GPU205/212 remain separate; this CPU-only trial supplies no new
GPU timing or image-parity evidence.

Private reproduction: `admission-owned255-v1` owns the build/run/capture/package
scripts and frozen sources. `admission-dependencies254-v1/agent-domain/qualification255`
owns the numerical campaign and viewport audit; `agent-metadata/compare255` owns
the hash-checked first contained-scope/scheduler analysis and its tests;
`agent-metadata/compare256` owns the original-control comparison. All reside in
the existing profiling root, outside Git. Game packets and generated binaries
remain uncommitted.
