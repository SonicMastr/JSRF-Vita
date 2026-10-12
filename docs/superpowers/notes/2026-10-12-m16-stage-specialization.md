# Prioritize the texture-stage fragment path

The existing complete opening-route census (`rhi-census-native-v5.json`)
contains245,313 draws.231,371, or94.32%, use the texture-stage path, split
across11 stage/alpha configurations. Only13,942 use register combiners.
The current GLES2 stage fragment unconditionally samples two textures and
evaluates stage-operation/argument selections plus the generic alpha test.
Specializing register combiners alone leaves most draws on this interpreter.

The largest configuration is101,385 FixedFunction draws with two modulate
stages. Five configurations cover every141,202 FixedFunction draw; this fits
the existing eight-entry fixed-program specialization budget if stage and
combiner entries share it. Native vertex pairs still require their own exact
stage key and the unchanged32-pair bound. All observed pipeline write masks
are full RGBA, so the Monster Hunter RGB-only/alpha certificate optimization
does not apply to this captured route.

An offline prototype adapts the frozen actual GLSL stage/alpha equations to
Cg, retaining operation order and alpha-reference quantization. Each observed
key substitutes compile-time selectors; numerical alpha reference and LOD
bias remain uniforms. SDK3.5 compiles generic and eleven specialized sources
atO1 with best precision and default algebraic/integer optimization. Every
program is parallel-mode and reports no shader-cost warnings.

| Program | Estimated cycles | Unconditional texture reads |
|---|---:|---:|
| Generic stage path |260.5 |2 |
| Largest two-modulate configuration |26 |2 |
| One-modulate configuration |22 |1 |
| Diffuse-only configuration |21 |0 |
| All observed specialized configurations |6–30 |0–2 |

The draw-weighted specialized estimate is24.55cycles. Draw count is not
fragment count, and estimated cycles are not GPU duration or FPS. This is an
offline Cg adaptation, not the actual vitaGL translator output. It establishes
a stronger next target, not pixel correctness or a production speedup.
All source/GXP/SDB files, compiler logs, cost reports, census counts and hashes
are in `Desktop/jsrf-razor/JSRF-Razor-stage-cost-v1-20261012`.

Next implement exact GLES2 stage specialization, using a bounded shared fixed
variant cache and the existing generic shader on rejection/saturation. Keep
the original equations, numeric constants, texture semantics and alpha-byte
rounding. Extend native pair identity with its stage key; preserve the32-pair
cap. Fixed stage warmup must retain the fixed vertex compiler profile and
occur before guest/watchdog startup. Test stage keys, both vertex paths,
alpha changes, cache isolation and actual-device pixels, then compare warm
actual JSRF with paired CPU/GPU artifacts. Do not adopt from cost estimates.

This follows the [Monster Hunter shader-specialization approach](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/shader-specializations.md):
remove work that the current draw cannot use and verify GPU time. Its timings
and approximations are not JSRF acceptance evidence. The active objective is
stable59.94Hz on the Vita, with existing correctness/memory gates unchanged.

## Exact implementation and actual JSRF evidence

The new stage emitter preserves the original equations, chain termination,
pre-stage CURRENT reads, final clamp and byte alpha comparison. Numeric alpha
reference and LOD remain uniforms. It keeps varying declarations in the driver
order and omits unused texture fetches. Native pairs include the exact stage
key. Fixed stage and combiner entries share the existing eight-entry limit;
native pairs retain their32-entry limit. A cold fixed-stage miss queues an
owned non-strict startup plan, preserving the fixed vertex compiler profile.

Regression checks first exposed native pairs ignoring stage structure and
startup rejecting non-strict plans. The actual Vita stage-pixels-v1 probe
passes five selected cases/2,198 assertions: all stage operations/arguments,
alpha-byte boundaries and native-versus-CPU pixels across declaration formats.
Nine other backend cases were unselected. All selected cases execute. Its own
SELF/ELF/source/profile/diagnostics/hashes are frozen under Desktop/jsrf-razor.
Quick desktop checks on the final changes pass70 cases/5,388 assertions,
including an additional intermediate-clamp ordering check.

The first cold actual JSRF trialv33 fails at the unchanged ten-second watchdog.
CPU-fallback stage keys consume the fixed bank before combiners arrive, and
repeated directory scans cost about700ms per new warmup plan. No CPU capture
phase is reached; own binaries/logs remain in the failed package. The corrected
policy permits only FixedFunction draws to start stage admissions; transformed
draws can reuse existing entries. A small32-slot startup index stores occupancy
and short fingerprints. New fingerprints read no older records; matching hash
candidates still require exact framed driver/checksum/source/profile identity.

Corrected trialv36 completes its50 virtual-second opening run. Its programmable
draw total remains95,802, but cold queue saturation moves more draws to CPU:
53,494 GPU and42,308 CPU, versus86,227/9,575 on baselinev31. Guest peaks remain
100,737,024 reserved/93,237,248 committed bytes. Configuration restoration is
byte-exact and no application remains. The final FPS line is2971; the faster
renderer emits no warning naming final frame2998, so the qualification does
not claim an observed final frame number.

| Matching garage window | Baselinev31 | Stagev36 | Ratio |
|---|---:|---:|---:|
|2821 |1.72FPS |13.94FPS |8.10x |
|2881 |1.73FPS |14.16FPS |8.18x |
|2941 |1.73FPS |14.01FPS |8.10x |

These are exploratory unpaced windows with the same warm snapshot and virtual
route, not stable59.94Hz or whole-game production qualification. Window2821
precedes the CPU capture;2881/2941 follow it. The500ms PC request captures
544.699ms/220,173 samples, resolves1,242 functions, and exports with no native
errors. SELF digest and runtime fingerprint/segments verify matching symbols.
PC samples are not a timed PFT function timeline. Own raw CPU/SELF/ELF/source,
shader cache and qualification are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v36-20261012`.

The next startup retires a completed warmup request only after its exact
identity has a checksum-valid binary cache passing metadata and SDK GXP checks
for both stages. Failed, unexported and malformed requests stay occupied. This
preserves the32-slot pending/failed queue and live-program limits while making
successful iterations reusable. Trialv37 completes and retains a separate
5,130,012-byte SGX at display3060. Razor's native loader reports zero data errors
and warnings; GUI/replay remains unverified. No simultaneous CPU or PMON capture
runs. Known PMON correlation failures remain open. Startup retires31 validated
completed requests and queues ten new pairs without saturation.

Warm trialv38 completes after those ten pairs compile. Admission returns to
baseline86,227 GPU/9,575 CPU draws, with unchanged guest peaks and exact
configuration restoration. Matching garage windows2821/2881/2941 run at
13.23/13.34/13.30FPS, about7.7x baseline. Its clean named PC export contains
215,659 samples over587.258ms and1,255 resolved functions. The largest named
shares include vertex_intermediates_supported7.06%, store326.24%, run_game_row
5.27% and note_write4.89%. Samples are not exclusive timed function records.
Own CPU/SELF/ELF/source/cache are in the v38 package beside v37's SGX.

SDK shader-cost reports on GXPs actually used by v37 estimate19–26 cycles for
direct stages,260.5 for generic fixed stages, and71/79 for direct combiners.
Ten of eleven unique fragment reports complete; native generic-stage analysis
times out and its cost remains unknown. Four complete bounded reports have an
unavailable process exit code, documented with their raw reports. Estimates
are not measured GPU durations or weighted frame shares. No arithmetic/profile
changes follow from these reports alone. Stable60FPS, host-memory peaks,
protected images, hashes, audio and full milestone acceptance remain open.
