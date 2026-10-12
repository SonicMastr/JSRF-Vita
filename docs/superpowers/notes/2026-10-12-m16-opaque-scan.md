# Packed opaque certificate scan

Actual JSRF CPU v44 places opaque_stage_vertices at 8.17% of sampled PCs.
The measured material uses 28-byte records: Float3 position at 0, Float2 UV0
at 12, Float2 UV1 at 20, with no diffuse attribute (opaque white default).
Optimize that exact layout after the existing material, arena, declaration,
LOD and matrix checks. Every other layout keeps the generic scan.

ARMv7 NEON may classify two overlapping 16-byte loads using integer absolute
float32 bits: position xyz <=1e6 and all four UV components <=4096, including
finite classification. The extra fourth position lane is UV0.x; its stricter
UV bound covers the redundant position bound. Byte loads allow unaligned
vertices without aliasing a float or uint32 pointer. Both loads stay inside
the 28-byte record. Keep clip w products, addition order, absolute products
and cancellation guard scalar; no global Float4 or shader arithmetic change.
Other CPUs use the same packed scan with scalar classification.

The current VitaSDK compiler defines __ARM_NEON; rhi_commands uses -O3,
ffp-contract=off. Do not change compiler/FPSCR/clock/shader limits. The
unchanged-code RED devkit control compares frozen copies of b0c34ad:
26321 cases exact, including raw coordinate bits, matrices, unaligned input,
FZ modes and w-boundary neighbors. Nine alternating 2000-call/1024-vertex
rounds give 1066740/1066898 us (-0.0148%); the unchanged 5% gate fails, as
expected. SDK core0 mask readback verified; process exits 1.

Before adoption require exact differential decisions, a measured >=5% local
gain, warning-free build and actual JSRF CPU/SGX with unchanged opaque and
vertex draw counts. Local scan speed and PC shares do not prove FPS or timed
function durations. Stable60/full production gates remain open.

The GREEN paired device benchmark preserves all26321 decisions (15113 accept,
11208 reject), both FZ modes and verified core0 affinity. Nine alternating
rounds reduce the median1066935 to756363 us, a29.1088% local improvement;
the unchanged5% gate passes and the process exits0. Quick x86/x64 checks each
pass6 cases/493 assertions. Vita build remains warning-free.

Actual warm JSRF CPU v45 and separate GPU v46 each complete50 virtual seconds,
with11000 opaque draws,86227 GPU/9575 CPU vertex draws and unchanged guest
peaks100737024 reserved/93237248 committed. Configuration readback is exact,
HUD restored and the owned application absent. Own CPU SELF text grows384
bytes versus v44, with unchanged data/bss.

v45 contains228441 PC samples over559.329 ms and1243 resolved functions,
with clean native export and matching SELF/runtime identity. The scan share
falls8.1695% to6.6026%; this is sampled PC share, not exclusive duration.
CPU garage windows2821/2881/2941 are15.04/15.40/15.12 FPS versus v44's
15.03/15.59/15.13. GPU uncaptured2881/2941 are15.25/15.12 versus v43's
15.22/15.12. These measurements establish no whole-game FPS gain; GPU2821
is capture-affected and excluded. Stable60 remains open.

v46 SGX is15383000 bytes; native loader reports zero data errors/warnings,
while GUI/replay remains unverified. Timed PFT and PMON correlation problems
remain open. Both traces, exact binaries, frozen source, hashes and local
RED/GREEN controls are indexed under Desktop/jsrf-razor. v45's unchanged
shader cache snapshot was exported after v46, with this provenance explicit.
