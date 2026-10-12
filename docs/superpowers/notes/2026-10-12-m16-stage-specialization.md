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
