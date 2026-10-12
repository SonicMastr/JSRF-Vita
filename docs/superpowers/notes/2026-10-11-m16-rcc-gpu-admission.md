# VitaGL RCC GPU admission

M16-D3 qualifies a driver-specific finite enclosure for NV2A RCC when its
input interval spans zero. RCC clamps signed reciprocal infinities to
`+/-2^64` (M3b facts section 4); rejecting the interval before applying that
clamp unnecessarily selects CPU execution. This change encloses both signs
and retains all later intermediate overflow checks.

The portable API remains conservative by default. VitaGL opts in through its
driver traits after strict-profile device qualification. Ordinary RCP/RSQ,
nonfinite source values, temporary headroom, point-size requirements, complete
shader identity, immutable draw ownership and the 128-vertex grouping stay
unchanged. The direct GXM diagnostic has not opted in.

## Device evidence

The independent raw-emitter probe passes one case / 515 assertions on Vita.
It exercises input and constant sources, both source-negation settings,
signed zero, `+/-2^-64`, `+/-FLT_MIN`, and the opposite finite clamp boundary.
Two observing scales make both very large and very small signed endpoints
visible against the CPU interpreter at the existing 2/255 tolerance.
The compiler observer passes through the production arguments: vertex O1,
fast-math 0, precision 0, integer optimization 1; fragment O1, fast-math 1,
precision 0, integer optimization 1.

The captured-binding interval diagnostic changes eligibility from 17 GPU /
12 CPU to 25 GPU / 4 CPU. The four retained fallbacks are one exceptional
constant binding and three RSQ domain failures. This diagnostic alone does
not establish GPU execution.

The first actual-backend replay passes one selected case / 382 assertions
across all 29 captured bindings. Each binding compares its raw NV2A draw with
an independently lowered owned CPU draw; every RGB channel stays within
2/255 and original input bytes are preserved. Nine unrelated fixture cases
are excluded by the test filter. The replay uses captured vertex bytes,
constants, indices, target conversion and primitive settings with a diffuse
fragment path; it does not replay the original textures or materials.
The counted repeat passes one selected case / 614,843 assertions. All 29
images match the owned CPU images exactly; its explicit statistics assertion
confirms 25 GPU draws and four CPU fallbacks. Every captured draw contributes
visible pixels beyond the ordinary green fixture overlay. The large assertion
count includes the complete first-image byte-conversion comparison below.
The exact public RCC regression also passes one selected case / 515 assertions
on Vita; its eleven unrelated tests are excluded by the filter.

Private packages, matching SELF/ELF identities, source patches, compiler
profiles and device reports are retained under `Desktop/jsrf-razor`:

- `JSRF-Razor-GLES2-rcc-raw-v1-20261011`
- `JSRF-Razor-GLES2-rcc-live-v1-20261011`
- `JSRF-Razor-GLES2-rcc-live-v2-20261011`
- `JSRF-Razor-GLES2-rcc-public-v2-20261011`

The fast replay converts BMP surfaces once to RGB24 and copies rows with
their actual pitch. Before relying on that path, it compares the complete
first image against the original per-pixel reader byte for byte. This is
private test iteration work; production rendering and readbacks are unchanged.

## Validation and limits

Targeted domain/driver checks pass six cases / 257 assertions. The selected
vertex/driver unit checks pass 96 cases / 783,698 assertions. Incremental
portable GCC, Clang, FMA and ARMv7 checks pass; AArch64 is explicitly skipped
because its compiler is absent. The actual native Vita SELF builds without
warnings. The raw RCC regression runs only on Vita.

## Actual JSRF

The v8 CPU-profile run completes through guest frame 2398 with 49,371 GPU
vertex draws and 7,047 CPU fallbacks, versus the previous run's 34,029 and
22,389. The same 56,418 programmable draws are accounted for: 15,342 draws
move from CPU fallback to the GPU. Guest arena peaks stay 100,737,024 bytes
reserved / 93,237,248 bytes committed, highest end `0x08640000`.
`run-for elapsed`, application absence and exact configuration readback pass.
The intentional Razor breakpoint monitor exit `-1` is recovered; the game's
process exit code remains unobserved.

The matching CPU package is
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v8-20261011`:
SELF `0030809D4F2760C26B2340834EF995B181DC2ED24622A4655B917CD954E7068A`,
ELF `720BAD1A03826FB6EA941417CE3C32FA08B483788304E517FC29B0DBA237C4F1`.
Startup PFT contains 410 named timed records / 215 names, three unresolved;
late-title contains 5,719 records / 463 names, two unresolved, in 324.771 ms.
Both have a frequency warning and ten native loader errors. Dropped callgraph
fragments make the function timelines partial; raw RZR, loader logs, matching
symbols and quality reports are retained. Coverage increases, but the
late-title slowdown persists. This is not an established whole-game FPS gain.

The separate GPU v9 run also completes with 49,371 GPU / 7,047 CPU draws,
the same guest peaks, exact configuration readback and restored HUD settings.
Its SGX frame is 27,433,512 bytes, SHA256
`7E1CD9B21B3D9584802FF67DF93E57013D19E8185EE0EDA3525A7A66C812C71F`.
Razor's native SGX loader reports zero data errors and warnings. GUI viewing
and replay remain unverified. Its own SELF is
`2255028C02B71EC4F3277AF50F31451A0B8E37F353C9FF950546A1E4A81042F9`,
ELF `0F4E7AB55D9E3CB8D221044ADBB6634A58254484FCF85E5D5F251F247778E26E`.

The v9 PMON is retained as failed qualification: native loading reports missing
vertex/fragment job-active metrics and cannot correlate it. The configured
group is 0; the installed Razor guide lists that group as Overview and the
device log confirms the HUD settings file was read. Its raw file and failure
log are preserved, not replaced by an unsupported-export success claim.
The v10 PMON-only retry also completes the same route, preserves the same
draw counters and guest peaks, restores configuration/HUD settings, and
fails native loading with the same missing job-active metric error. Removing
the simultaneous SGX trigger does not resolve this failure. Its SELF is
`CFAC8630B153330132D9F5FC60545714BB536DA7D7DD4464AA4B27FBCA275D83`,
ELF `5E004D7ACDBEA3301697EB039334E89F41560C65D30AB0AD91A16E88EF9A0AAF`.
The clean older GPU v4 performance trace remains available with its own
executable. The v11 high-rate PMON trial, using the same frozen executable
as v10, also completes and fails with the same correlation error. Neither
removing the simultaneous SGX trigger nor increasing sampling to high
resolves it; the cause of the missing metrics is not established.

## Three application cores

The user's affinity steering targets cores 0-2; do not use the reserved fourth
core. SDL's Vita thread creation currently passes affinity zero and inherits
the caller's priority. The existing xd3d8 pool explicitly selects two workers
on Vita, but the renderer's owned native CPU fallback runs serial batches.
Moving work to the GPU does not automatically parallelize those remaining
fallbacks.

Private scheduler analysis unions overlapping game-process ThreadBar intervals
per core and clips them to the capture length. Late-title game-process
occupancy is 0.35%, 71.32% and 34.69% on cores 0, 1 and 2 respectively.
Unioned non-idle intervals across all recorded processes are 3.01%, 71.38%
and 35.83%, so this interval also shows substantial recorded core-0 headroom.
The main/render thread contributes 231.56 ms on core 1 and the busy guest
thread 110.92 ms on core 2. These are instrumented captured intervals, not
production utilization or affinity-mask observations. A mostly single-core
bar does not prove explicit pinning. Per-core JSON reports are retained beside
the CPU traces. Measure partitioning the native fallback before selecting
worker count, pinning or priorities; preserve independent scratch and exact
packets. Affinity/priorities have not changed in this RCC commit.

The finite range proof and captured pixels do not establish whole-game FPS,
complete NV2A coverage, material correctness, final memory qualification or
gameplay/hash/audio acceptance.
