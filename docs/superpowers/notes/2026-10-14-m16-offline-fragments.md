# M16: offline fragment trial184

GPU180's sampled window has more fragment than vertex activity. Trial184
targets that GPU work through the existing VitaGL program cache, preserving
every GPU180 vertex payload, source identity, numeric option and memory budget.
Runtime compilation remains O1; no driver or application GXM wrapper changes.

## Controlled compiler inputs

The33 retained pairs contain15 unique fragments. Original SDB Cg text is used
unchanged for installed PSP2 Cg compiler3.5 build13276 O1 and O3 controls.
The original runtime SDBs report build13225; compiler equivalence is unproven.
All successful compiles have zero diagnostics. Fastmath remains true,
fastprecision false and fastint true, matching these original fragments.

The first attempt placed -bestprecision after -fastmath. Its generated XML
reported fastmath=false, so the numeric-option gate rejected it before use.
The rejected artifacts are preserved. The corrected command order restores
the original flags; O1/O3 controls differ only optimization level and output
paths. Effective XML flags, not command spelling alone, establish that fact.

Examples from vendor static analysis (estimated cycles, not measured time):

| Fragment | O1 | O3 | Texture-read count |
|---|---:|---:|---|
| Color stages |19|13|unchanged0|
| Two-texture stages |26|17|unchanged2|
| Three-texture combiner |79|55|unchanged3|
| Another three-texture combiner |71|50|unchanged3|
| Two-texture variant |260.5|139.5|unchanged2|

The last example increases SAs47 to79; a lower estimated cycle count does not
prove improved hardware occupancy or GPU duration. All qualified variants
retain parallel execution mode. One generic fragment's vendor analysis times
out for both levels; its complete original O1 serialized block is retained.
No static costs are converted into a game FPS gain or a passed timing gate.

## Import contract and actual-build preparation

Fourteen unique O3 fragments cover32 of33 pairs. Independent review rereads
all33 cache records: exact source identity, prefix132 and entire length-prefixed
GPU180 vertex serialization are unchanged. Every selected fragment's parameter
dictionary matches its original, including index and all12 metadata bytes.
Each fragment matrix count is verified zero. GXP/SDB GUIDs, exact Cg source,
effective flags, framing, checksum and collision-free driver+identity keys pass.
The unqualified generic fragment keeps its entire original payload.

The public C++ decoder/metadata/key validator accepts33 records, zero plans,
and rejects a wrong driver. The full Vita GPU build completes warning-free.
Frozen SELF SHA256:
82bfd440b50e78df0a86b06605c3ff52f719843256a3c9d8beb27fc8df4ccbf7;
ELF SHA256:
a596d9481becfce193a369ea7822f17604445d17abdce5de905539b716d513c0.
Source code matches frozen168; only the private cache policy identity changes.
The shader archive remains GPU7f118305 and isolated vitaShaRK61744515.

Device staging preserves existing files and reads back all33 new records
exactly. Fourteen new GUID associations with own GXP/Cg files have42 exact
host0 readbacks. Expanded offline SDBs are host provenance files; no native
association-buffer budget is increased. Actual Razor source resolution remains
unqualified until inspected.

The actual280-second JSRF route completes after an idle-devkit reboot with
unchanged memory-setting readback. Application absent, prior configuration
readback exact and HUD restored; the guest exit code remains unobserved.
Own SELF/ELF hashes match. Final uncaptured log windows report8.5–8.6FPS.
Capture-affected frame2401 reports3.84FPS and is excluded from comparisons.
Lifetime totals are122141 GPU vertex draws and22207 CPU fallbacks, not
PMON-window counts. These are unpaired observations, not an attributed gain.

The fresh group45/low100K/medium32MiB PMON passes all ten required global/core
Vertex and Fragment Processing Job Active lookups, required predicate0 and
final validator0; one native process/frame and50967 rows. In its509.66ms sample:
vertex91.56ms/17.9649%, fragment128.43ms/25.1992%, union218.68ms/42.9070%.
GPU180's separate192.42ms fragment window is unpaired. Episodes are not
individual draws or proven complete-frame durations; percentages use tick
unions and displayed milliseconds retain native rounding.

The separate SGX native loader reports only unsupported SQLite export, zero
other errors/warnings, and raw bytes unchanged. Thirteen of14 selected O3
fragments have exact declared GXP bytes resident in that SGX. This proves
captured byte presence, not draw attribution or complete cache consumption.
GUI association/replay, complete per-draw timings and pixel equality remain
unqualified; no production adoption or stable60 claim.

The runner's original identity.json inherits stale179 compiler/cache fields
because the freeze adapter changed its replacement needle. That metadata did
not control the build or game configuration. Preserve it: a separate
identity-reconciliation.json binds the actual frozen header, source policy,
seed and staging hashes. Zero prepared startup plans do not prove complete
runtime cache consumption. All raw traces, symbols, sources, timeline/CSV/JSON,
review, reconciliation and checksums remain in
Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v184-20261014.
