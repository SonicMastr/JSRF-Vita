# M16 measured GXM vertex-pair capacity

The earlier census found 97 layout/material/pipeline/shader combinations. That
count does not measure patched vertex/fragment pairs: raster state, inherited
vertex uniforms, primitive choice and unused inputs do not necessarily select
another pair. Enlarging the 32-pair cache from that count would be premature.

## Observer contract

`--rhi-census` now includes `vertex_pair_model`. It uses exact recorded shader
identity (one separate fixed-function source), the same typed binding planners
and normalized blend key as `VertexPrograms`, and the fragment selector shared
with the device implementation. Numeric CPU fallbacks and PreTransformed draws
do not enter the fixed/native pair cache. The numeric guard still runs once per
draw; no retained snapshot owners, GPU handles or normal-game work are added.

Two models assume every recorded raw program has an offline bank entry. The
generic model uses the shared full-fragment interpreter. The specialized model
assumes every exact live combiner key has an offline entry and distinguishes its
identity. Both assumptions are explicit in JSON; neither is GPU qualification.
Partial banks can mix generic/specialized pairs, so these are two configurations,
not universal lower/upper bounds for every bank policy.

Each model reports lifetime distinct pairs, peak distinct pairs within a frame
and the union of three consecutive submissions, including empty frames. This
last window is hypothetical: it does not observe vertex/fragment completion or
authorize cache eviction. Pair identities and frame sets are bounded by the
existing metadata limit. A structural rejection, unsupported binding or model
exhaustion marks this model incomplete and stops its peak accumulation; the
remaining census can continue. Inspect both census and pair-model completeness.

## Actual game evidence

The native host repeats the 50-virtual-second warm `new_game.txt` observer route
from title to early garage. Its 2,998 executed RHI frames / 245,241 draws match
all 34 fields of the previous native report exactly. The new pair model is the
only additional JSON field. The hybrid host independently executes 2,999 frames /
245,313 draws; its one extra deadline-tail frame does not change pair demand.
Both entire 2,999-frame guest hash logs match the ordinary longer reference.

| Potential pairs | Generic | All live specialized combiners |
|---|---:|---:|
| Lifetime distinct | 24 | 24 |
| Peak within one frame | 20 | 20 |
| Peak three-submission working set | 20 | 20 |

Both hosts have complete models, zero frame gaps and identical pair results.
The existing 32-pair limit accommodates this measured route in both modeled
configurations. No cache expansion or retirement policy is needed for this
prefix. This does not establish capacity for later game routes, patched USSE
memory use, or live-bank output parity. The 4 MiB / 128-image texture pool still
cannot hold the measured approximately 19 MiB / 230-image route.

## Validation

Test-first RED: three census cases / eleven assertions failed with absent pair
counts/reporting. Tests now cover dynamic raster/vertex-state reuse, distinct
point/linear fragment keys, generic versus specialized combiner identity,
numeric CPU fallback exclusion, bounded model failure, advancing empty-frame
windows and release of snapshot owners. Windows x86/x64 and Linux GCC/Clang each
pass 76 selected cases / 5,338 assertions. Normal/Razor GXM and native Vita builds
pass with warnings as errors. The extraction of the fragment selector preserves
the device's previous decision order; this checkpoint adds no new GPU feature.
The admission log also reserves enough text for full-width 64-bit counters and
both retained-pair/source counts, so long-running diagnostics retain those fields.

Reports contain user shader words and remain private outside the repository.
Fresh observer reports, hash logs, executables, build/test evidence and source
overlay are retained with an immutable hash inventory. No timing, GPU cycles,
bandwidth or FPS claim follows from the observer.
