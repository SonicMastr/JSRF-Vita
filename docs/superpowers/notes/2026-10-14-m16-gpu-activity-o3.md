# M16: sampled GPU activity and the isolated O3 trial

## Actual JSRF177 timing

Actual177's group45/low100K PMON passes native correlation: ten required
Vertex/Fragment Processing Job Active lookups, positive paired rows,
required-metric predicate0 and final populated-frame validator0.
An offline bounded native-consumer read supplies all16 event streams.

| Observed window quantity | Razor-native ms | Window share |
|---|---:|---:|
| First through last sampled timestamp |509.66|100%|
| Vertex active, union of four GPU cores |181.33|35.58%|
| Fragment active, union of four GPU cores |195.97|38.45%|
| Vertex OR fragment active |376.03|73.78%|

This establishes significant measured work in both stages. V/F overlap and
core totals cannot be added as elapsed frame time. Vertex streams touch both
window edges. PDS batch records are not unique draws. CPU160 and SGX177 are
separate captures, with no proven same-frame identity. GUI/replay and complete
frame qualification remain open. There is no FPS or performance-gain claim.

PMON SHA256:
066d074e9920c9651a6aaea4b7942974bbe4b5a4ea086f14a1ec764f5a5b1bf7.
It remained unchanged. Its Desktop package contains GPU/activity-analysis-v1:
timeline.html, interval CSV/JSON, native/CDB logs, converter proof, source
scripts and independent numerical review. Own SELF/ELF remain beside it.

### Units and read bounds

Installed PSP2Razor.dll SHA256:
4c980c74098b1f125a4968dfe2a93198bc0e8cc46659793b917e5f9538f7b92b.
The native serializer/display path binds the conversion, without assumed
hardware clock names. RVA1C8CC4 increments32-byte-record count;1C8CCB advances
the cursor;1C8CE0 stores its initialized end. At1C8D52 reads require count1..4096,
type0 and self-relative payload+count*32 equal that end. Every actual read
contains exactly the declared words; endpoints match observed timestamp rows.
Three empty uKernel streams remain empty observations.

RVA206060 calls1D60B0 with the same model as the constructed jobs/frames.
For a duration difference, preserve ordered binary64 multiplication by model
word18, division by word14, +0.5, uint64 rounding, then division by word18 and
multiplication1000. Actual model words are333000000/111000000. This reproduces
Razor-reported milliseconds, not a particular GUI Summary aggregate.
Initial extraction failed on debugger quoting/MASM syntax; corrected v3 and
independent review pass. CLI1 is unsupported GPU SQLite export, separately
from successful correlation and numerical analysis.

## O3-only actual-JSRF candidate

The current renderer selects vitaShaRK SAFE/O1. The public enum maps FAST to
O3. An isolated178 build changes that field through the existing public
vglSetupRuntimeShaderCompiler calls at initialization and each shader stage.
NV2A vertex fast-math remains false; fragment's existing fast-math remains true;
fastprecision remains false, fastint true. Existing clocks, memory, stack,
queue, admission, textures, draw order and profiling contracts remain.
Compiler identity participates in cache/plan keys: O1 binaries cannot silently
serve O3 lookups.

| Same actual translated vertex source | O1 GXP bytes | O3 GXP bytes | O1/O3 integer ops |
|---|---:|---:|---:|
|2aebc316b2f5005b|13200|7240|857/182|
|8085d0011ce7aa2c|11824|6544|758/159|

All O1/O2/O3 offline compiles are warning-free with nofastmath/bestprecision.
Installed shaderperf disassembly shows less integer Boolean bookkeeping,
with similar dynamic palette loads. The192-register array is not an unrolled
192-way selection. Temporaries rise4→72 and6→60, which may reduce occupancy.
Size/static estimates are not execution gains. Exact runtime output, pixels
and scene pacing still require testing.

The strict full JSRF link is warning-free. Source-code comparison against
frozen168 reports no drift; only the private compiler header changes. Actual
Ninja dependencies bind both compiler-context and cache-identity owners to it.
SELF/ELF, link map, recipes, hashes and profile evidence are frozen for178.
Its first actual run discovers new-profile startup plans; that cold run is
not a warmed performance comparison. No default adoption.

### Actual178 failure and narrower179 follow-up

Global O3 failed before gameplay. Launch exits1 after475575ms; run-for completion
is false. The newlib heap reports67104768 bytes obtained,67104688 in use and80
free against its unchanged67108864-byte budget during cold startup compilation.
The app is absent, prior device configuration/HUD readbacks match, and no fresh
PMON exists. This is a rejected global profile, with no GPU/FPS gain. Logs and
own SELF/ELF remain in the178 Desktop folder. No heap increase or threshold change.

The revised179 trial applies O3 only when both vertex and strict_vertex are true;
generic vertex programs and all fragments remain O1. It uses the same public
VitaGL compiler API and unchanged numeric flags. The private compiler identity
explicitly adds strictNvVertex=O3. The strict full link is warning-free; no public
code differs from frozen168. Actual dependency records bind both context and
cache owners to the revised private header.

To avoid another generic startup compile/discovery cycle, an offline seed uses
the existing cache/plan codecs:12 non-NV pairs retain identical O1 binary bytes,
after both stages' SDB options confirm their unchanged profile;21 strict NV2A
pairs become exact source/binding plans with no old NV2A binary reuse.
Fresh host checks decode every plan back to its original source identity,
validate each reused pair's metadata and reject a wrong driver. The21 plans fit
the unchanged32-slot bound. All33 new files receive exact device SHA256 readbacks;
existing files are preserved. This is cache preparation, not runtime qualification.
The real179 run owns the devkit and requests the same280s route/group45 low/32MiB
capture as177 after startup warmup. Its result is still pending.

The separate proved W=1 fragment-projection candidate is not combined with
O3. Compact relative palettes need actual per-ARL bounds; Boolean admission
does not prove a small palette. Exact program-specific CPU admission remains
under investigation. The CPU worker follow-up failed from model capacity;
no implementation is implied.

## Trial179 closure and offline180

The application stopped during startup shader warmup after seven NV pairs were stored. The final allocation report shows 67,104,768 bytes obtained, 65,482,520 in use and 1,622,248 free within the unchanged 67,108,864-byte newlib heap budget. The allocation could not be satisfied. The exact allocation lifetime/root cause is unproven.

The application is absent, prior device configuration readback matches exactly and HUD configuration is restored (completion.json). The bounded route did not finish; no fresh PMON/SGX or performance gain was qualified. Keep this run's own SELF/ELF and logs. Raw runtime PCs have not been correctly relocated for symbolization and should not be quoted as identified functions.

Next trial 180 imports 19 offline O3 NV vertex binaries and two explicit unchanged O1 fallbacks through VitaGL's public program cache. Runtime compilation and every other stage remain O1. No heap/stack/pool/queue/clock change or manual GXM intervention is involved. This is a separate unqualified experiment.

Offline180 public C++ decoder/metadata/key checks pass for33 records. Independent review passes21 NV pairs, exact bindings,19 new GUID/XMLSDB/source/numeric-option matches,2 unchanged O1 payloads and unchanged fragment associations. PC compiler XML reports3.5 build13276; runtime associations report13225, so numerical/pixel equivalence requires actual qualification. Source code matches frozen168; a private compiler-identity suffix distinguishes this mixed policy. No public optimization adoption.

### Actual180 result

Offline O3 cache import completed the280-second actual JSRF route; run-for elapsed, app absent and exact prior configuration/HUD restore. 104418 GPU vertex draws/15879 CPU fallbacks lifetime; notPMON-window counts. Native PMON lookup10/10, required predicate0/final validator0, onePmonProcess/onePmonFrame;50967 rows. Own509.66ms window: vertex97.48ms/19.1265%, fragment192.42ms/37.7546%, union288.62ms/56.6299%. Native SGX loader reports only unsupported SQLite export, no other errors/warnings. GUI/replay/pixels unqualified. Observed lower vertex activity than177 is unpaired and is not an attributed saving; late5–6FPS remains. No adoption. Per-capture Desktop timeline/CSV/JSON/native-proof and matching SELF/ELF retained. The PC/compiler-version difference is explicit in offline-import-review.md.

Compact typed-fetch CPU proof181 passed its host semantics/operation-state differential but failed unchanged5% speed gate:43.6307%slower (742491.386us control/1066445.747us candidate). Stopped after first round, no ARM/device/public integration. Do not repeat these prototypes unchanged. Material-bank conditional-fetch sidecar resumed after180 import review; main has not integrated it.

CPU182 completed actual JSRF with identical180 shader payloads and its own
CPU-tracer archive/symbols. Its copy attribution, runner completion distinction
and stopped material-bank route are recorded in
[the CPU182 follow-up](2026-10-14-m16-cpu182-copy-and-uniforms.md).
