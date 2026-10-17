# GPU-only vertices270: removed routing, title-scene tests and profiling

The user's direction removes numeric proof admission and automatic CPU vertex
fallback from GLES2 NV2A draws. The recorder preserves owned raw inputs and
reports missing GPU payloads. The renderer directly selects a GPU program,
uploads inputs and draws; an unavailable program reports an error. Memory,
layout and index checks remain. Explicit CPU references remain in tests.

Removing fallback exposed a real GPU exceptional-value failure: infinity minus
infinity produced a different raster result. GPU ADD/MAD/dot and reciprocal
helpers now use immutable special-value uniforms. Point relowering preserves
the original declared bindings. Focused integrated verification passes 103
cases and 39,274 assertions; the Vita CPU and GPU profile builds are warning-free.
These checks do not establish Vita rendering or frame-rate improvement.

Actual JSRF270 warmup reached frame 1073 and compiled its first new GPU pair in
44,317 ms. It saved the binary, then displayed the game's disc-error screen. Main
stopped only that owned application. A fresh run loaded that binary and
reached frame 1111, then encountered another cold pair. During compilation the
64 MiB newlib heap exhausted: 67,065,704 bytes used, 39,064 free. The allocation
failure occurred on the audio DPC thread; the main thread had been observed
inside SceShaccCg. This locates the failing allocation, not every heap owner.
No memory budget or watchdog was increased.

The runtime fingerprint confirms removed routing, but neither run qualifies
complete gameplay rendering. The gameplay CPU capture waiter did not acquire
a qualifying frame. A separate cold-compilation diagnostic capture failed
with Razor's stop-synchronisation timeout; its logs are retained, not offered
as a valid trace. Both applications are absent and configuration readback
matches the preserved original. GPU271 is frozen separately, not yet run.

Next work is exact-pair preparation before gameplay, followed by real JSRF
render checks and separate CPU/GPU captures. Do not restore CPU fallback or
resume proof optimization to hide the startup failure. All binaries, images,
raw logs and future captures remain outside source control under
Desktop/jsrf-razor. No stable 60 FPS or production performance claim is supported.

A private utility now recovers 24 exact plans from 274 NV2A draws in full frame
snapshots 2251 and 2851, using the production generator and original wire format.
This covers the failing pair, not every game scene. A startup-only test272
claimed that pair before audio and guest startup but remained in compilation
after 373,680 ms total execution. Main stopped the owned app and restored its
configuration. No compiler completion or memory-fit result is established.
The next iteration uses an exact host translator and the installed PC compiler;
old binaries cannot be relabeled under the new source identities.

The host translator reproduces both retained devkit Cg stages byte for byte,
including varying semantics and attribute order. The installed PC compiler
compiled the problematic pair at O1 with strict vertex arithmetic in 14.837 s
(vertex) and 0.050 s (fragment). This is preparation time, not a runtime gain.
Twenty-two of the 24 captured pairs completed the initial bounded batch; two
larger vertex stages exceeded its 40 s host deadline. Their diagnostics remain
preserved while a separate longer host-only experiment runs at unchanged flags.

A private assembler derives attribute resource indices from compiler XML,
replays VitaGL's binding order and writes its verified program export format.
All scalar/vector uniform types are checked; no matrix metadata is guessed.
The prefix for the retained device pair matches exactly. Forty-four separate
CPU/GPU-driver cache records pass the production RHI decoder, GXP metadata
checks and encode/decode roundtrip. Truncation, checksum corruption and changed
identity are rejected. Device SDK validation and actual JSRF rendering remain
required. Existing runtime-exported pair20 and all failed startup markers were
preserved. Measurement273 uses the frozen CPU270 image with these prepared
records; it is not yet a qualified performance result.

Both remaining PC O1 vertex stages completed with unchanged strict flags in a
separate bounded host experiment. All24pairs now have exact CPU/GPU cache records.
Actual run273 imported new programs but was stopped at a still-missing cold
pair before staging completed. Run274 imported both formerly slow pairs, rendered
the title city/logo and reported16557GPUdraws/0CPUfallbacks. No new cache miss
was observed in the tested window. Neither run establishes whole-game coverage.

CPU274 sampled capture resolves1442function names from673367samples over1155ms;
176379samples are module-only,68797unresolved and10414ambiguous. Across7complete
renderer scopes, mean inclusive wall time is72.534ms, passes60.948ms and frame
validation9.854ms.4064draw markers occur across those7frames. These overlap and
include profiling overhead; they are not additive exclusive CPU costs. The title
scene logs about6FPS before capture; no runtime speedup has been qualified.

The separate PFT diagnostic contains1418named timed records/411names but reports
dropped callgraph fragments and a frequency warning. Its totals are unqualified.
The monitor then observed a software breakpoint before the requested180sec run
completed; main stopped only its owned app and restored/readback configuration.
The sampled trace remains usable evidence of the observed window. GPU271 is
now running separately with CPU scopesOFF, high1M/96MiB/group45 public VitaGL
profiling. Its PMON correlation and timings are pending.

GPU271 closed after the trace ring completed and a later unseen shader at frame
1490 entered cold compilation (key9f310ef2c1c0a3f2). Main stopped only its owned
process; application absent, configuration and HUD restored/readback exact.
Requested run duration did not complete. This confirms24preparedpairs do not
cover every encountered program. No CPU fallback was restored.

The100664012-byte PMON uses group45/high rate/high size. Native Razor validates
the required metric group, but final correlation returns2/processes0 and reports
that the trace is too small. Zero complete correlated frames are established.
It is explicitly invalid for frame/per-draw GPU timing. Raw file, native logs,
matching SELF/ELF and associations remain under Desktop/jsrf-razor; no numeric
GPU cost or production speedup is claimed from it. The sampled CPU274 evidence
and its PFT limitations remain separate. Source audit identifies conservative
shader lane liveness as a possible cleanup, but compiler dead-code elimination
may already remove it; no measured benefit justifies selecting it yet.

## Constant bookkeeping, rejected uploads, and live GPU timing (2026-10-15)

Constant writes and snapshots no longer maintain numeric-validity metadata.
The owned bank contains3072bytes of values (previously3104); explicit diagnostic
queries still compute validity on request. Exact bytes, overlap behavior and
bounds remain tested. This does not restore admission or CPU vertex fallback.
Clean280 builds warning-free;106focusedtests/39298assertions pass after removing
the rejected native-uniform experiment. Actual280 measurement is in progress.

Cache276 compared immutable snapshots per linked program; actual native-uniform
scope increased from23.365ms/1701calls in274 to52.737ms/1710calls. NEON equality278
reduced aggregate memcmp sampling but still took52.445ms/1701calls. Renderer
scope means72.534->77.511/77.177ms respectively. Separate sampled windows and
inclusive overlapping scopes do not establish exact caller-exclusive costs.
Both candidates are rejected and their cache code removed. Matching sampled
CPU traces, SELF/ELF and complete caveats remain in Desktop/jsrf-razor. Neither
run completed its requested duration; owned apps stopped and configuration
restored. These are usable sampled windows, not whole-run qualifications.

GPU271 high/high raw metric-window audit measures152.914ms. The native metric
predicate passes but correlation still reports trace too small/zero frames.
Do not lower rate silently or label this a valid timing trace.

A separate official Razor HUD live-report279 run used frozenGPU271 through
VitaGL HAVE_DEVKIT/HAVE_RAZOR, CPU scopes/tracerOFF. CSV FILE output produced
102complete four-job groups; the8192byte raw file ends with a partial line,
whose entire frame is excluded. Late report frames1200..1460 (27reports) average
vertex job sum0.663704ms and fragment job sum20.864074ms. These include HUD jobs;
stage overlap means sums are not additive GPU frame latency, and GPU report
frame IDs are not assumed equal to game log IDs. This is live job timing, not a
correlated PMON/per-draw trace. The run completed, logged71013GPUdraws/0CPUfallbacks,
and restored device config/HUD (next280prior-state snapshot independently matches).
The report and summary are under Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-live-v279-20261015.
No FPS gain, full scene coverage or stable60 claim follows.

Clean280 actual135second run completed:71979GPUdraws/0CPUfallbacks, QPCdrift0.00%,
appabsent/configrestored. Sampled637075samples/1442resolvedfunctions/1110.9ms.
Native-uniform23.311946ms/1701calls versus27423.364712ms/1701calls; six complete
renderer scopes70.353350ms versus baseline seven72.533606ms. These independent
short windows do not qualify an FPS gain. Title BMP inspected: coherent city,
logo and NewGame/LoadGame/VS menu. ~9.8s probe readback precedes sampled window.
Monitor-1 at Razor software breakpoint is recovered by explicit later
run-for elapsed; no production crash claim. No new GPU trace belongs to280.

Native collision281 completed135seconds with1719calls:1672native/47retained
original (97.266%).77679GPUdraws/0CPUfallbacks. Preboot original comparisons PASS,
appabsent/config/HUDrestored. Six complete frame bars173.728ms vs280172.259ms;
renderer72.464ms vs70.353ms with differing draw markers3526vs4064. No net gain
is established. The native body includes inlined stores, so raw store-helper
share falling6.57->6.21% is not exclusive subtree savings.

Actual281 source attribution uses a debug-only -g1 recompile. Stripping debug
makes the entire object byte-identical to the exact captured candidate object;
function size4404matches. SELF runtimebase0x810872C0 maps to ELF0x810312C0 and
object0x1D8. A direct unadjusted ELF addr2line lookup was rejected as wrong;
correct per-function offsets and debug object supply the retained mapping.
5415/9311native-run PC samples (58.157%) map to candidate.cpp:96's repeated
six-selector validity loop. These are optimized-source sample attributions,
not exact times. The next private283 keeps every qualification/traversal rule
and replaces that six-shift loop with one tested exact bitfield predicate.
Full-mesh preflight is not removed or cached. Zero CPU vertex fallback remains.
