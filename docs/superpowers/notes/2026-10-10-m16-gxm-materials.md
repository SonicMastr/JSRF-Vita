# M16: owned native GXM material shaders

The full generic combiner established correctness but was much too expensive
over a full screen. This change specializes the same M16-D2 arithmetic lowering
into strict offline Cg, and integrates the bank into both fixed/owned-CPU
vertices and native NV2A vertex/fragment pairs through the diagnostic RHI.
It does not enable the game's GXM renderer or complete NV2A coverage.

## Identity, ownership and fallback

All 42 structural words participate in exact material identity. Numeric
stage/final colors, fog, bump coefficients, alpha reference and sampling
dimensions/filter choice remain reflected current-draw uniforms. Each source
is registered once, with at most 32 material/blend programs retained without
eviction. Source identity also participates in the native vertex pair key;
fragment patching uses the exact vertex GXP, preserving sparse TEXCOORD linkage.
Missing/full-bank keys fall back to the counted generic GPU combiner. Invalid
SDK handles terminate acceptance and are released after draining/unbinding.

Embedding verifies the exact key/source/GXP/SDB digests, strict fragment
profile and current emitter identity, including regenerated source bytes.
Host tools and matching compiled programs are reused. An actual cache check
changed one GXP: 139 programs were reused and the changed program recompiled;
all 140 then verified. Python tests reject stale/re-signed source, compiler
flags/profile, malformed keys, duplicate names and path traversal. An in-place
source-generation regression failed first, then passed after snapshotting
all input keys before writing canonical output names.

Strict compilation exposed and fixed Cg-specific issues: GLSL `mod` becomes
`fmod` only for the rounded nonnegative LSB-mux byte, sampling uses
`texel_step` instead of shadowing the built-in `step`, and Never-alpha kills
through the always-zero reserved `alpha_test.x` binding. The strict compiler
rejects a constant unconditional kill or unreachable required return.
The GLES2 default dialect retains its original expressions.

No per-draw image expansion or additional CDRAM copy is introduced. Persistent
textures retain their existing fragment-retired revisions. Geometry still
copies once into its bounded mapped pool. Specialized draws avoid generic
input-byte unpacking and skip reserving uniforms when the compiler eliminated
all numeric parameters. These statements describe code/ownership, not a new
measured main-to-CDRAM bandwidth result.

## Actual device coverage

Normal frozen material-all v2 and Razor material-all v1 ran on the devkit at
unchanged 333 MHz CPU, 222 MHz bus and 111 MHz active GPU clocks. Both geometry
pools pass the 162 CPU-reference cases, existing streaming/presentation/blend/
texture checks and exact context memory restoration. The ordinary bounded
context reports 40 specialized and 129 generic draws, zero missing keys and
118 budget fallbacks. That saturation is expected and remains visible.

Fresh contexts in batches of 24 separately require each matching bank draw to
specialize. In each pool, **155 actual specialized draws** pass within 2/255,
covering maps, destinations, MSB/LSB mux, blue-to-alpha, final flags, shared/
unique constants, four texture-stage modes, point/manual-linear sampling,
all alpha comparisons, changed constants under the same key and an observable
eight-stage dependency chain. Four fixed-function cases remain generic.
The 140 distinct synthetic material GXPs total 86,824 bytes, range 328–2,112.
They are build artifacts, not committed data or production shader coverage.

The private native-vertex probe also passes 27 CPU/GPU pixel comparisons at
error 0/255 per pool, including full-combiner source linkage. It reports 34 GPU
and 31 CPU draws after pressure, with one bank miss, one numeric rejection,
29 bounded-pair fallbacks and 32 retained pairs. Different material identity
uses separate native pairs instead of incorrectly aliasing the generic pair.
Both generic and specialized pressure contexts retain 32 native pairs plus
32 fixed blend pairs. SDK-reported fragment USSE allocation is 1,197,368 bytes
for generic and 50,168 bytes for specialized, under the same bounded 3 MiB
reservation. All three memory pools restore exactly after teardown.

## Performance evidence and limits

Matched unobserved normal timing includes submission, retirement, display and
readback; it is neither pure GPU cycles nor game FPS:

| Full-screen case | Generic main / CDRAM, microseconds | Specialized main / CDRAM, microseconds |
|---|---:|---:|
| One stage | 1,431,220 / 1,415,642 | 12,700 / 12,208 |
| Eight redundant overwrites | 5,323,843 / 5,344,504 | 16,088 / 16,034 |
| Eight dependent stages | Not measured | 32,299 / 32,586 |

The overwrite case is deliberately redundant and can be pruned. The separate
dependent case keeps all eight stages observable. Offline `psp2shaderperf`
reports 11 estimated cycles for the simple material and 103 for the dependent
chain, with no warnings. Static estimates are not measured GPU cycles.

Fresh Razor captured display 350 around the one-stage full-screen draw and
presentation. Capture overhead makes its first timing roughly 488 ms; exclude
that observer interval from the normal comparison. The captured SGX is
4,632,588 bytes in the earlier two-key run; the latest capture has its own
digest below. Occam loads the specialized SGX promptly but explicitly rejects
SQLite export: `This model type cannot be exported.` GPU capture analysis
through a supported reader remains pending. No analyzed hardware cycle or
production FPS improvement is claimed.

## Validation and retained identities

Windows x86/x64 selected tests: 67 cases / 2,808 assertions each. Linux GCC and
Clang selected RHI checks: 91 cases / 30,570 assertions each, with headless
GPU checks explicitly skipped. Seven Python bank checks pass with actual host
emitters. Normal/Razor smoke and empty-bank native-host builds are warning-free.
The GLSL ES 1.00 build validation remains enabled.

Private normal material-all v2:
SELF `965bbd034a33ad60c9dc3c1f8fbf532fa03135bc98af7d19f2e891ceb6a1bb84`;
ELF `d9fe40a2e1f33faeb851f7b72c35092f93cfb2dd8c99842970cd42ec6b1b33fa`.

Private Razor material-all v1:
SELF `421fc337d25471b8d7c526a8acf4ede0b433a49b14d839942113ce98a602658e`;
ELF `0c04622b36861c8f0a608c6837b702716e22a491c619d97bcd450c87cafee389`;
SGX `b55fea5aa4335bfaede08cf588121992798e8c30228a0c8cb4af097f8192f76c`.

Banks, binaries, SDBs, captures and source inventories remain private. The
original devkit memory mode 1 is restored; post-reboot readback confirms 1
and only shell PID `0x00031f75`.

Game-derived material census/bank admission, complete GXM state/targets/
formats/texture modes, production memory budgets, other-platform GPU vertex
integration and matched real-game Razor/image/hash/audio/FPS checks remain.
Whole-milestone review, full integration checks and PR/merge remain pending.
