# M16: end-to-end vertex admission investigation

Current direction supersedes proof optimization: the user requests removal of
the proof AND CPU vertex fallbacks. The [GPU-only design](../specs/2026-10-14-m16-gpu-only-vertices.md)
replaces GLES2's routing; historical measurements/results below stay unchanged.
Cache integration268 is stopped and unapplied. GPU-only implementation270 has
removed the backend proof/fallback branches; actual Vita runs exposed cold
compilation stalls and heap exhaustion. See [result270](2026-10-14-m16-gpu-only-result.md).
This is not a measured frame-rate improvement or completed milestone.

Historical follow-through before that direction: [exact constant-query reuse261](2026-10-14-m16-exact-constant-queries.md)
has completed actual A9 qualification and measured a2.440ms/frame reduction in
recorded admission CPU time in independent Razor windows. It remains a private
candidate pending maintainable integration. The [consumed-constant gate262](../specs/2026-10-14-m16-consumed-constant-gate.md)
was followed through the complete Draw boundary in263: the new GPU route ran,
but its final numeric state differed from the CPU route. It is not adopted;
see the [completed route investigation](2026-10-14-m16-consumed-constant-result.md).
The current [point-interval product trial265](../specs/2026-10-14-m16-point-interval-products.md)
tested removing duplicate arithmetic inside accepted proofs. Its host checks
passed, but actual Vita admission CPU time did not improve, so it is not adopted;
see [result265](2026-10-14-m16-point-interval-result.md). Historical
measurements below retain their original populations, instrumentation and limits.

The first maintained cache refactor has now completed [A9 qualification266](2026-10-14-m16-query-integration-result.md):
all live inputs match, but48 independent rounded-MAD samples change public/helper
comparison flags. The stricter integration contract fails. The next implementation
preserves generic generated code while sharing the source rules; no production
cache integration is claimed yet.

Status: end-to-end source/dataflow audit plus actual-JSRF component and
per-program measurements from run 251. No admission rewrite is accepted by this
investigation. This supersedes certificate hit counts as the basis for
selecting the next optimization.

## Measured answer: where admission spends time

Run 251 executed JSRF on the devkit through TMServer/host0, using the unchanged
serial admission algorithm with insertion-only observers. Eight completed
frames 1321..1328 contain 1,963 admission calls across 20 exact shader/layout/
primitive/policy groups: 1,817 accepted and 146 rejected. Every frame's exclusive
stages sum to its independently bracketed helper duration. Clock regressions,
counter saturation, missing roots and accounting failures are zero.

| Admission stage | Median elapsed ms/frame | Share of summed helper time over eight frames |
|---|---:|---:|
| Interval proof | 46.093 | 52.02% |
| Build input ranges | 23.036 | 26.41% |
| Check bound constant lanes | 10.400 | 11.94% |
| Build dense constant ranges | 5.952 | 6.85% |
| Metadata, layout, retry bookkeeping and other work | Separate stages retained in evidence | 2.78% |

Helper median is 87.900 ms. Shader lookup and CPU fallback are separate sibling
measurements: medians 1.3855 ms and 27.6005 ms respectively. Stage medians are not
additive; the shares use additive sums over the same eight frames.

**Repeated proof and input-range construction account for 78.43% of admission.**
About 90.64% of proof time belongs to calls that ultimately pass. Fixing only
failed admissions therefore leaves most proof work intact. Metadata/layout
checks and shader-cache lookup have much smaller measured ceilings.

The previously identified unused subnormal constant affects two distinct
runtime groups with the same P0 code/maps/layout family. Their CPU fallback
averages 6.837 ms and 11.092 ms/frame: 17.929 ms combined, about 66.45% of all fallback
time in this run. This is gross fallback work, not a promised saving: accepting
those draws would introduce GPU admission, selected raw uploads and GPU work.
The groups remain separate in the evidence. P1/P2 normalization-proof failures
and P3 consumed NaNs remain separate causes; there is no blanket bypass.

The next structural design must remove repeated work on accepted draws as
well as false fallbacks. Its input should be shader dependencies and owned
geometry/constant summaries with explicit lifetimes, rather than another
generic certificate lookup followed by fresh membership scans. Whole-output
reuse is not justified by the retained cross-frame tuple audit. Previously
rejected prepared-table and straight-line proof trials remain rejected; these
measurements do not make them faster. Proof time has not yet been split into
operand fetch, relative-row unions, arithmetic, libm and dispatch, so selecting
one of those as the dominant internal cost would still be a guess.

### Qualification and limits

Removing the helper hooks restores the original source byte-for-byte. Direct
instrumented-helper and actual recording-wrapper qualification each pass 52,352
host comparisons; 19,648 CPU-fallback comparisons also pass. Verdict, exact
reason, represented source, full host floating-point state and errno agree.
Final sources compile against VitaSDK headers with warnings as errors; the
full 183-step Vita build is warning-free. This is host numerical comparison plus
an actual Vita measurement run, not an A9 differential numerical qualification.

The offline descriptor checker independently decodes/lowers the original
retained packets. All 20 measured groups match complete input/constant maps and
static layouts. Nineteen groups use relative constants, so the current lowering
binds the full 192-row bank even when a particular shader/draw consumes less.
Missing map tails are rejected. Accepted/rejected totals,
per-group sibling outcomes, reasons, observers, bounded samples and calibration
are checked; raw FPSCR/errno samples are retained without masking or replay.

All elapsed costs include hooks and scheduling. The raw clock calibration is
766 us for 1,026 calls, including its loop; no estimate is subtracted. Diagnostic
lookup/aggregation costs 6.879..7.557 ms/frame outside the helper. Console reporting
costs 386.499..918.758 ms/frame after the measurements, making whole-frame FPS
unsuitable for performance comparison. Do not interpret 87.9 ms versus an older
78.6 ms control as an optimization regression or add the separate stage medians.

Open the matching CPU PC/PFT captures and ELF under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-admission-v251-20261014`. PC capture has 849,655
process samples, with 70,863 unresolved and 184,594 module-only samples. PFT has
6,544 named timed records but remains **LIMITED, NOT CLEAN**: one frequency
warning and 15 native loader/callgraph errors. Its individual function timings
are diagnostic, not the basis for this component table. The CPU capture windows
are not asserted to coincide with all eight measured frames. No new GPU timing
trace, visual parity, production adoption or FPS gain is claimed.

The run reached its configured duration, left no application, and restored the
device options/HUD. The Razor breakpoint caused monitor exit -1; game exit status
was not observed. Frozen 251 binaries and sources are retained. Build 253 restores
the original serial renderer/helper in 181 warning-free steps with measurement
sources and scopes disabled; this restoration is build-only evidence.

The authoritative checkout is `codex/m16` at committed `4612baa`, with the
existing working changes. The main checkout is older. Private evidence is
outside Git under `jsrf-m16-profile-20261010`; user-openable captures are under
`Desktop/jsrf-razor`. No game packets or generated translation belong here.

## What admission actually does

Admission is a CPU proof that a particular owned draw can use the GPU vertex
shader. It does not transform the vertices. The GPU later performs that work.
The proof is conservative: failure can mean insufficient proof rather than an
invalid vertex. It is separate from GL shader compilation and frame validation.

```mermaid
flowchart TD
    A[Guest draw and shader state] --> B[Validate guest ranges and convert indices]
    B --> C[Optional indexed vertex compaction]
    C --> D[Copy raw vertices and constants into an owned frame]
    D --> E[Validate frame commands, layouts and indices]
    E --> F[Check numeric bindings and build input ranges]
    F --> G[Propagate ranges through NV2A shader instructions]
    G -->|Accepted| H[Find or create VitaGL shader pair]
    G -->|Rejected| I[Execute CPU vertex shader and clip conversion]
    H -->|Pair unavailable| I
    H -->|Pair available| J[Upload selected raw vertices and uniforms]
    I --> K[Upload expanded CPU output]
    J --> L[VitaGL draw]
    K --> L
```

## Full path and ownership

| Stage | Current work | Source anchor |
|---|---|---|
| Shader creation | Parse declaration, own microcode, decode and prepare CPU execution, find exact native kernel, build immutable GPU snapshot | `libs/xd3d8/src/shaders.cpp:195` |
| GPU snapshot creation | Own full header-sized microcode including post-END words, decode/lower, prepare fallback, compute static binding-envelope eligibility once | `libs/rhi/src/vertex_payload.cpp:10` |
| Guest draw | Scan indices for min/max, bound guest reads, convert topology, optionally remap sparse indexed vertices | `libs/xd3d8/src/draw_recorder.cpp:260`, `indexed_vertices.cpp:6` |
| Owned recording | Write viewport constants; copy bound constants, dimensions/depth and raw vertex bytes; derive compact physical layout | `libs/xd3d8/src/vertex_program.cpp:168`, `libs/rhi/src/vertex_payload.cpp:62` |
| Frame validation | Check command ordering, ranges, layout, primitive counts, every referenced index, texture presence | `libs/rhi/src/validate.cpp:63`, `:98` |
| Binding admission | Check owned ranges/counts, all bound constant lanes, physical attribute layout, and raw input bit classes | `libs/rhi/src/native_vertices.cpp:319` |
| Interval admission | Construct dense constant ranges, scan attribute bounds in groups of 128 vertices, propagate decoded shader ranges, sometimes retry four-vertex leaves | `libs/rhi/src/native_vertices.cpp:382` |
| GPU pair selection | Search bounded variant cache by retained snapshot, full layout, pixel key and point mode; otherwise exact lowered-source deduplication and creation | `libs/rhi/src/gles2/programs.cpp:328` |
| CPU fallback | Rebuild constant state, unpack inputs, execute native kernel or batch interpreter, convert output to clip space, apply texture-coordinate scales, copy output/indices | `libs/rhi/src/native_vertices.cpp:181` |
| Transfer/submission | Upload selected draw-relative vertices and indices; send constants/target uniforms; bind textures/state; issue draw | `libs/rhi/src/gles2/gles2_backend.cpp:409`, `draw_buffers.h:15` |

Shader lifetime and per-draw lifetime are already separated. The shader snapshot
owns immutable code and prepared metadata. Every draw owns its constant bits and
target dimensions through `VertexDrawData`. Vertex/index bytes belong to its
frame arena before enqueue; the renderer does not read mutable guest vertex
memory. A shader handle, guest address or allocator address alone is not a
safe cross-frame content version. Indexed compaction can additionally replace
the original guest source with recorder-owned scratch before the frame copy.

The frame handoff is already asynchronous: `D3DDevice_Swap` moves the completed
recording into `FrameQueue` (`libs/xd3d8/src/present.cpp:65`); the render loop
pops an owned frame, calls `backend.execute`, then resets/recycles that frame
(`host_common/render_loop.cpp:19`, `libs/rhi/src/frame_queue.cpp:39`). Vita
constructs a queue of capacity two with three fresh-recording allowances
(`host_native/boot.cpp:473`). Under the ordinary policy a pending frame can be
dropped and its resource commands moved forward (`frame_queue.cpp:83`). This
already permits guest recording to overlap rendering; "pipeline frames" is
not a new optimization by itself. New preparation jobs would have to respect
this bounded ownership, recycling and dropped-frame/resource lifecycle.

The lowering marks all 192 constant rows bound if any instruction uses relative
addressing (`libs/xshader/src/glsl_vertex.cpp:102`). This conservatively propagates
into three different costs: copying 3,072 constant bytes per recorded draw,
classifying all 768 lanes during admission, and rebuilding a 6,144-byte range
table. Accepted relative shaders also upload the 192-row uniform array
(`gles2_backend.cpp:421`). A large binding set is therefore not evidence that
all those rows and lanes are semantically consumed by that specific shader.

## Original admission, in execution order

1. Clear the reason; validate payload, stride, range, whole-vertex size and
   binding counts (`native_vertices.cpp:321`).
2. Select point policy and whether the shader's once-computed broad binding
   proof suffices (`:341`). Points require the interval path.
3. Classify every bound constant lane using integer magnitude bits (`:347`).
   Both signed zeros and normal values of magnitude at most 2^62 pass.
   Subnormals, nonfinite values and larger magnitudes reject before scanning
   vertices. Integer classification avoids hiding subnormals under FPSCR.FZ.
4. Check attribute formats, compact slot order and offsets (`:359`). On the
   binding-only path, scan float attribute classes and return without intervals.
   Normalized bytes need no exceptional-float scan.
5. Otherwise zero the 192-row constant-range table and scatter each bound lane
   into an exact point interval (`:385`). Undeclared/out-of-range values stay zero.
6. For each group of at most 128 vertices, zero 16 input-register ranges, then
   scan each declared attribute in original vertex order (`:396`). Float inputs
   are classified and min/max bounds collected in the same traversal. Missing
   FLOATn lanes are padded `(0,0,0,1)`; signed-zero ties retain the first value.
   Packed bytes use integer extrema followed by endpoint normalization.
7. Run the generic range interpreter once per group (`:437`). It validates each
   instruction again, fetches/swizzles source ranges, executes MAC/ILU range
   arithmetic, updates temporary/address/output state, and stops at END or first
   failure (`libs/xshader/src/vertex_domain.cpp:209`).
8. If an interval failure occurs on a draw of 5–32 vertices, retry parts of at
   most four vertices by recursively calling the **complete helper** (`:443`).
   This repeats metadata checks, constant classification, constant-range setup
   and scanning. There are at most eight leaf calls; a failed retry restores
   the original first failure reason. Larger failures immediately fall back.

The common successful interval path has no explicit heap allocation in these
two functions. It does have substantial stack-state initialization, repeated
dynamic instruction dispatch and double-precision endpoint arithmetic. Failure
reason construction can allocate. Relative constant fetches union every row in
the bounded address interval, not just one selected row
(`vertex_domain.cpp:54`). Shader length alone therefore does not predict cost.

The interval interpreter already recognizes identical operands in self-DP3/DP4
and DPH's three-product portion, and uses a square enclosure
(`vertex_domain.cpp:102`). Recommending that as a
new optimization would repeat existing work. Independent per-component bounds
still lose correlations: three component intervals can all contain zero even
when no actual vector in the group has zero length.

The cached broad property is itself a full interval proof over the preliminary
binding envelope, not an opcode whitelist. There are no admitted binding-only
draws in the eight logged actual228 frames. Read-only audit249 aggregates the
existing observed-domain records: 1,817 admitted draws execute 2,931 proofs;
146 rejected draws execute 119. Of 101 small draws entering refinement, 80
accepted 16-vertex draws require one failed parent and four successful leaves.
There are 349 leaf calls beyond those 101 parent calls. These are repeated
complete invocations, not disjoint 128-vertex groups or measured retry cost.

Audit249 also inventories the source operations. One ordinary vector MAD
models 16 double products, eight double sums and eight outward-rounding calls.
An accepted RSQ branch performs two double square roots, two double divisions
and eight unconditional nextafter steps, plus possible endpoint corrections.
A single relative constant fetch can merge up to 192 rows, separately for each
used operand. The original interpreter evaluates/validates all four fetched
lanes even for scalar ILU operations, and computes results before masked writes.
These are specific algorithmic costs to measure, not ARM cycle estimates.

## Work repeated across boundaries

Some metadata checks overlap between the producer, frame validator, admission
helper and CPU fallback. These are distinct public trust boundaries today;
removing checks requires an explicit validated-packet contract. Their visible
duplication is not proof that they dominate cost.

More significant repeated work is demonstrated directly by source:

- Every interval draw rebuilds dense constant ranges even though all constant
  bits are already owned; recursive retries rebuild the same ranges again.
- Every group reinterprets the same immutable decoded instruction metadata.
- Input scans and interval proofs happen before a cached failed GPU-pair lookup
  can send a structurally supported draw to CPU fallback.
- A rejected draw can scan inputs for admission and then read/unpack those same
  inputs to execute the CPU shader. It can also rebuild constant state twice.
- A relative shader copies, classifies, initializes and uploads a conservative
  full register bank even when a more precise program proof could establish a
  smaller consumed set.

On Vita, the frame-wide vertex uploader returns immediately when
`patches_vertex_offsets` is true (`gles2_backend.cpp:271`). The selected raw or
fallback packet is uploaded by `draw_buffers.h` after admission. There is no
source basis for claiming this path first uploads raw vertices to CDRAM and
then uploads fallback output for the same draw. Driver internal copies and
allocation/wait costs require their own evidence.

## Actual JSRF costs and the limits of existing evidence

Original-path control238 provides five complete contained CPU scope frames:

| Scope | Median wall time |
|---|---:|
| GLES2 frame execute | 182.450 ms |
| Vertex admission | 78.583 ms |
| CPU vertex fallback | 25.738 ms |
| Draw buffer uploads | 22.074 ms |
| Draw submission | 10.156 ms |

There are 242 top-level admission calls and 17 fallback calls per contained
frame. Labels are inclusive and must not be summed into a frame total. This
is an instrumented difficult-title scene, not a production FPS qualification.
Earlier original-path214 also measured mean frame validation of 11.118 ms;
that whole scope cannot be attributed exclusively to its index scan.

Read-only audit250 verifies control238's SELF, ELF and database hashes and
translates PCs using the recorded executable segment base. Direct original
admission has 65,224 samples (8.839% of process samples); the interval function
has 60,870 (8.249%); GPU pair lookup has only 681 (0.092%). These exclude callees
and are **not elapsed component times**. Forty hot addresses have symbol names
but no DWARF source locations. Existing PFT hierarchy has dropped/illegal
records and cannot supply a clean hierarchical partition.

Matching original-helper disassembly also establishes the work at the four
most-sampled PCs, without substituting the private candidate's assembly:

| ELF PC | Sample hits at that instruction | Compiled loop containing it |
|---|---:|---|
| `0x81675cb0` | 23,703 | FLOAT3 scalar loads to padded stack temporary, then NEON class/bounds scan |
| `0x816759f0` | 17,089 | Bound-constant address/load and NEON bit-classification loop |
| `0x81675b2a` | 8,108 | Constant-register map lookup and dense point-range scatter after 6,144-byte memset |
| `0x81675d3a` | 7,383 | FLOAT2 padded stack temporary followed by NEON class/bounds scan |

These locations corroborate that scanning and setup remain substantial work
alongside interval propagation. Periodic samples can cluster at loop entries;
the hit counts cannot be interpreted as the elapsed cost of individual
instructions, stages or a proposed replacement.

The same-binary private envelope trial243 avoided 2,219/3,050 proof calls in
the captured training corpus, but actual median admission increased to 83.365 ms
and execute to 187.207 ms. That configuration is rejected. Old-table237 also
regressed. This is why reducing proof-call counts, isolated-helper time or
cache misses is insufficient to select the next rewrite.

The rejected cache's source explains what its hit count omits. In frozen237
`candidate/native230.cpp:216`, the fast attempt occurs after the original
constant and layout guards but before dense constant ranges and grouped input
bounds. `candidate/fast230.h:104` then traverses every bound constant lane again
with scalar exponent/quantum/envelope membership work. At `:114` it scans all
float input components for quality. A hit avoids the later range-building and
propagation; it does **not** avoid the earlier constant guard or its own fresh
input scan. A miss can pay these extra attempts and still run the original
path. This is a source-established tradeoff, not a measured assignment of the
regression to one loop. The original-path component investigation must precede
another attempt to optimize this tradeoff.

## Fallback causes established from actual packets

Read-only audit246 runs the unchanged original helper on eight actual228 frames
(1321–1328): 146/1,963 draws reject, representing 45,545 vertices. Four complete
program/declaration identities account for every rejection:

| Identity | Exact first blocker | Rejected draws / vertices |
|---|---|---:|
| P0, 21 instructions, stride 36 | Bound c97.w is subnormal `0x0006a12b` | 32 / 35,648 |
| P1, 62 instructions, stride 48 | Grouped RSQ proof fails at instruction 51 | 64 / 5,936 |
| P2, 69 instructions, stride 48 | Grouped RSQ proof fails at instruction 58 | 26 / 1,945 |
| P3, 16 instructions, stride 36 | Consumed v2.xyz contains quiet NaNs | 24 / 2,016 |

P0 accounts for 78.27% of fallback vertices, **not a measured 78.27% of fallback
time**. Audit246 proves that c97.w is not consumed by this program/capture,
including its relative reads. A copied diagnostic snapshot replacing just that
lane with +0 passes the unchanged helper; scalar VertexOut bits match at all
35,648 represented vertices. Original data and actual reject verdicts stay
unchanged. This identifies a concrete over-conservative gate; it does not
authorize changing guest constants or qualify a new GPU path.

For P1/P2 every one of the 7,881 represented vertices passes the unchanged
helper individually. Their grouped bounds lose enough correlation to reject
RSQ after self-DP3. This identifies a precision limitation of the proof, rather
than exceptional input data. Per-vertex proofs would add CPU work; they are a
diagnostic, not the proposed runtime replacement.

P3 really consumes the NaN lanes. Its 144 affected vertices reject individually;
1,872 other represented vertices pass. A blanket bypass would change behavior.

An exact complete-input previous-frame fallback-output cache has **zero matches
among 127 draws with an observed predecessor frame**: geometry and targets
match, but constants change. Packets also omit original indices, texture scales,
owner FP state and kernel selection. Whole-output caching is not currently a
supported shortcut.

## Follow-up: relative constant dependency and union census254

Decode/operand analysis confirms that all 19 relative-constant groups genuinely
consume dynamically indexed constants: 175 sites across 15 programs. An unused
relative flag is not responsible for their full-bank bindings. Static read sets
alone do not establish narrower dynamic address bounds or unused lanes.

An insertion-only census of the complete original helper on the same 1,963
retained draws records 26,149 relative fetches. Of these, 16,660 fetch one row;
9,489 span multiple rows, with observed widths 1..77. Thus a 192-row shader
binding does not mean every fetch unions all 192 rows. Across all fetches,
842,256 of 1,514,832 four-lane union operations repeat an earlier exact query
within the same draw (55.60%). All 6,144-byte constant tables compared across
recursive proofs match. These are operation counts, not elapsed savings.

Accepted groups G12/G17/G10/G14 contain 76.94% of repeated union operations.
G18, the largest accepted-Prover group, has 5,600 relative fetches and **zero
multi-row unions**. A union memo would leave that group's expensive proofs
intact and add lookup work to its singleton fetches. This rules out claiming
that one such cache solves the dominant proof category.

Exact run251 disassembly and PC ownership identify 10,598 samples in three
row-union loops, 15.26% of samples attributed to the domain function. Sample
shares are not elapsed time or the removable fraction. There are no resolved
DWARF lines for those PCs; identification uses disassembly and the range-row
layout. The census preserves verdicts, reasons, source bytes, full host MXCSR/
x87 state and errno for all 1,963 draws under its single documented host seed.
It is neither an ARM parity test nor an optimized implementation.

Reproduction and exact per-draw queries are retained under
`admission-dependencies254-v1/agent-domain/REPORT.md`, `summary254.json`,
`queries254.jsonl` and their frozen source manifests in the profiling root.

## Rewrite targets and remaining decision evidence

### Tiny draws: measure native execution against proving GPU eligibility

The bounded follow-up census257 identifies a particularly expensive mismatch:
G18 spends approximately10.5ms/frame in complete admission on **ten draws with
16 vertices each**. All80 draws across eight retained frames have16 vertices.
Each first grouped proof fails, then four four-vertex proofs pass:80 failed
roots and320 successful leaves. Median proof time alone is6.9035ms/frame.
The group has no multi-row constant unions, so a union memo misses this cost.

The existing generated native registry contains an exact full137-word match
for this34-instruction program: kernel67. The actual251 ELF contains its
matching registry entry and5,660-byte Thumb function. This establishes available
code, not the runtime pointer selected by each historical draw (packets do not
record that pointer). There is one represented geometry and80 distinct complete
constant banks, so complete transformed output is not constant across these draws.

This motivates measuring **existing complete CPU lowering versus admission plus
GPU setup** for this exact small-draw population. Proving16 vertices safe for
GPU execution need not be cheaper than executing their native kernel. No CPU
lowering timing, status equivalence, image equivalence or policy change is
established by this census. Original indices/other missing draw state must be
included in an actual JSRF comparison, along with changed uploads/uniforms.
DEFAULT numeric/errno requirements remain unchanged; kernel existence alone
does not authorize skipping them. Do not extrapolate this to large meshes or
add a blanket vertex-count threshold without evidence.

Reproduction: `admission-dependencies254-v1/agent-domain/small-draw257` retains
the exact descriptor, all80 draw identities, kernel/ELF source matches,
per-frame costs and provenance. This is a candidate for removing entire proof
calls, rather than another interval-propagation micro-optimization.

The investigation also identifies three concrete categories worth evaluating, in
place of another broad certificate cache:

1. **Prove consumed constant rows/lanes more precisely.** This could remove the
   P0 false fallback and unnecessary full-bank work. Relative address bounds,
   actual vector fetch semantics, swizzles, undeclared zero inputs and all
   supported programs must remain correct. Do not mutate or sanitize constants.
2. **Separate immutable proof structure from changing data.** Prevalidated
   instruction/operand plans and reuse of one draw's constant ranges across
   retries could remove repeated interpretation/setup without retaining mutable
   guest pointers. Existing rejected straight-line specializations must be
   compared before implementing another one. Census254 narrows the exact
   draw-local union opportunity and shows where it cannot help.
3. **Improve proofs at the observed normalization failure.** Preserve enough
   vector correlation to avoid P1/P2 false fallbacks without replacing one
   cheap grouped proof with per-vertex CPU shader execution.

These are source-supported opportunities, not measured savings. Measurement251
now provides the original-path per-group/outcome costs for binding guards,
constant-range construction, attribute scanning, interval propagation, retry
and post-proof GPU-pair lookup. It preserves vertices/bytes, root/leaf proof
counts and final rejection reasons. Lookup/reporting is outside the helper
timer. There is no added cache, worker or numerical relaxation. Its ranking
places repeated accepted-draw preparation/proof first and the P0 false fallback
as the largest separate fallback target. The internal split of interval-proof
time remains unmeasured; source operation counts alone cannot rank its internals.

Default arithmetic/FPSCR/errno contracts remain binding. The prior private
renderer-certificate status exception does not extend to guest arithmetic,
CPU fallback, worker execution or arbitrary new paths. GPU-driver/image
qualification remains separate from interval-helper acceptance.

## Reproduction and pending measurements

`admission-investigation250-v1/analyze_baseline.py` reproduces the exact238 PC
audit and preserves `baseline238-pc.json`, `original-admission.txt` and
`original-domain.txt`. `fallback-census246-v1/REPORT.md`, `summary246.json`,
`diagnostics246.jsonl` and the source/hashing manifests retain the bounded
fallback audit. `prepared-analysis245-v1/REPORT.md` contains the actual243
rejection and trace-quality limits.

`admission-components251-v1` retains composition/tests, the complete build log,
frozen SELF/ELF/sources, actual runner and strict analysis. Runtime/test sources
are in `admission-runtime251-v1`; complete-helper qualification is in
`admission-qualification252-v1`. The Desktop251 package includes the measurements,
per-group ranking and traces. Build restoration evidence is in
`post-components253-v1`. All private directories are under the same temporary
profiling root unless the Desktop path is explicitly named. No fastest rewrite
or predicted frame-rate gain is asserted from these costs.

Independent read-only audits248 (RHI) and249 (domain) found no blocking mismatch
in this map. Audit249 provides a per-opcode source-operation inventory and
numeric-state/semantic boundaries. Audit248 supplies a concrete measurement
design: exclusive phases with nested retry accounting, exact full-program keys,
separate numeric-accept/GPU-selection counts, bounded integer logging, and
qualification of instrumentation overhead/effects before an actual run. The
unfinished248 red-test scaffold was never a passing implementation;251 is the
separate completed implementation with its own tests, frozen source/binaries,
qualification252 and actual measurements described above.

The investigation's first complete-route follow-up is
[small native draw trial258](2026-10-14-m16-small-native-draw-result.md).
It measures existing native execution, conversion, upload and submission in
actual JSRF against the original GPU route for the exact tiny-draw group.
The selected draw bodies are substantially cheaper; numerical and image
qualification remain explicit. A separate batching audit establishes which
actual command/material/index evidence is still missing, rather than assuming
that equal vertex programs imply mergeable draws.

The [actual-input A9 follow-up259](2026-10-14-m16-small-native-qualification.md)
passes2,560 complete native/interpreter CPU-lowering comparisons on80 actual
draws, including original indices and texture scales. Full-call CPU-route
observations preserve sampled status/errno, and the command census identifies
two compatible five-draw runs per frame. Neither result establishes original
GPU-route parity or an implemented batch.

### Larger categories after the tiny-draw experiment

Read-only audit259 matches all20 measured groups against full program words,
existing generated native kernels and the frozen251 ELF registry. A new native
shader implementation is not the prerequisite for a complete CPU-route trial.
Live snapshot selection and numerical behavior still require validation.

The largest remaining accepted-admission categories in the original251
measurement are G2/kernel40 at11.854ms/frame and G3/kernel43 at11.1055ms/frame.
Their accepted populations are391 and238 draws across eight frames. Both use
36-byte vertices and indexed triangle strips; G2 spans5..140 owned vertices per
draw, G3 spans20..308. Those are complete-category bounds, not a proposed size
threshold. G3's16 already-rejected draws are excluded from its accepted cost.

Among the four categories with repeated relative-row unions, G17/kernel41 leads
at8.257ms/frame, then G12/kernel28 at8.109375, G10/kernel21 at5.973250 and
G14/kernel12 at3.848375. These are means, with input/proof work already included;
they must not be added to nested stages. Accepted-population CPU-lowering costs
are unmeasured. Do not subtract these original instrumented251 numbers from a
later renderer total or turn them into projected FPS.

The concrete next comparison is therefore the existing complete native route
versus proof/GPU execution for one entire exact category, including conversion,
larger output transfers, pixel-program selection and submission. Adding another
prover specialization before that comparison would leave the larger structural
question unanswered. Source descriptors, full rankings and provenance are in
the259 Desktop package's `experiment259/agent-structural` folder.

That comparison is now [completed as census260](2026-10-14-m16-native-route-census-result.md).
The largest accepted categories are more expensive through existing complete
CPU lowering. Broad CPU routing raises independent complete renderer means
195.717 to243.322ms and is rejected. The measured alternative is no longer an
unknown: keep larger geometry on the GPU, remove repeated unsuccessful proof
where direct fallback is cheaper, and reduce preparation/transfer work.
G18 again benefits; already-CPU G11 exposes about4.108ms/frame of unsuccessful
proof. These are performance opportunities pending route-specific numerical and
output qualification. The source audit identifies a bounded public-VitaGL output
sink that can remove one CPU vertex-output copy without changing shader math.

### Measured repeated work and a bounded rewrite

The254 dependency follow-up retained1,514,832 lane-union operations:671,888 were
repeats within the same proof, with another170,368 repeated only across proofs.
The261 experiment reuses only exact raw signed query bounds within one proof,
before operand swizzle/negation. It preserves constant ownership, fold order,
signed-zero ties and out-of-bank zero inclusion; it does not use cross-frame
hashes or assume that changed constants remain valid. Singleton reads bypass it.

The private candidate passed97,792 actual A9 comparisons over all planned eight
frames and32 seeds, with full outgoing FPSCR (including NZCV), errno, verdict,
reason and input data matching. Five complete Razor execute windows per arm
record76.854490 to74.414413ms/frame of scheduled admission overlap. These are
independent windows, not paired-frame FPS measurements. One captured frame is
byte-identical; this does not establish sustained rendering parity. Full sources,
traces, matching symbols and raw checks remain under the separate261 Desktop
packages. Earlier incomplete qualification attempts remain explicitly incomplete.

The next larger rewrite262 tests precise constant consumption: the affected
program's packed-byte-derived address cannot reach row97, and its direct row97
operands select only xyz. The present whole-bank gate also rejects unused w.
An exact code/layout/map guard can therefore leave the original subnormal w
untouched while keeping every other constant, input and intermediate check.
Host replay changes exactly32 of1,963 admissions; it does not qualify the new
CPU-to-GPU route. Complete live lowering/admission status, actual GPU work,
images and net cost required qualification. The complete263 follow-up actually
used the GPU, but its outgoing numeric state differed at the real Draw boundary.
The [route result](2026-10-14-m16-consumed-constant-result.md) closes this target
without adoption; the guard is not a qualified production optimization.
