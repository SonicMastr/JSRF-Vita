# M16 shared GXM vertex registrations

## Change and ownership

The fixed/native pair cache formerly registered the same offline GXP once per
pair. Attribute layouts, fragment links and blend masks selected separate
registrations even when the compiled vertex program was identical. GXM's shader
patcher finds or creates a final vertex program from the registration plus fetch
descriptors (`gxm/shader_patcher.h`, `sceGxmShaderPatcherCreateVertexProgram`).

The backend now registers each immutable GXP once. A bounded 32-entry table owns
the IDs; existing pair keys and the 32-pair bound stay unchanged. GXP pointer
identity is valid because the compiled bank is immutable for backend lifetime.
Stored length must match even on reuse. New sources still receive size and
program validation before registration. No per-draw lookup, uploads, fences,
vertex expansion or shader compilation is added.

Each successful final-program creation owns one reference, including reused
fetch handles. Context-drained teardown releases every pair's fragment and
vertex references before unregistering sources once. Partial driver failures
retain created handles for terminal teardown. Whole-frame pair-budget rejection
still occurs before registration and must leave source/image counts unchanged.

`GXM native vertex admission` now also reports `registered vertex sources`,
covering both fixed and NV2A sources. This differs from retained pair count.

## Test-first device evidence

A focused device regression failed with “expected 1 got 32” after filling the
fixed pair cache. The instrumentation counted actual registered IDs before the
implementation changed. After sharing, both memory pools pass 52 submissions,
51 fixed GPU draws, all matrix/lighting/texgen/typed/default/point/index cases,
32-pair overflow/recovery and exact memory restoration with one registration.

| Same focused workload | Before | After |
|---|---:|---:|
| Registered sources / retained pairs | 32 / 32 | 1 / 32 |
| Vertex USSE bytes | 45312 | 41472 |
| Patcher host bytes | 25088 | 22475 |
| Fragment USSE bytes | 93440 | 93440 |

These patcher counters are not total process memory or an FPS measurement.
The backend's small registration table also consumes host storage. Existing
65,536-byte vertex / 3 MiB fragment / 768 KiB geometry reservations stay intact.

The normal native probe also passes 145 exact pixel cases, 24 exact point cases,
bank/numeric/budget fallback, full generic/material pressure and mixed fixed/
native recovery. Its 32 native pressure pairs use one source; mixed fixed/native
pairs use two. The Razor native probe passes the same cases and source-count
assertions in both pools. Windows x86/x64 and Linux GCC/Clang each pass 67
selected cases / 5235 assertions; all ten compiler logs are warning-free.

Full normal and Razor device runs each pass 1,588 frames / 1,654 scenes per
pool, retaining 32 fixed pairs with one source. Vertex USSE is 41,472 bytes;
fragment USSE remains 365,192 bytes. Native probe peak vertex USSE falls from
45,016 to 41,176 bytes; peak fragment USSE remains 2,528,408 bytes. Pixel
tolerances, numeric and budget fallbacks stay unchanged. All contexts restore
252,706,816 user / 117,440,512 CDRAM / 27,262,976 contiguous free bytes. After
testing, the original devkit memory setting 1 was restored and verified with
only the shell running.

The fresh frame-1475 Razor capture is 4,645,328 bytes, SHA256
`26f54cd71c849743316375284c93892d83305d18120031ac37af2c2e011d6df8`.
Occam loads it but refuses GPU-model export: “This model type cannot be
exported.” No GPU-cycle, bandwidth or FPS improvement is inferred. Packages,
matching shader banks/SDBs, logs, private probe sources and the capture are
retained outside the repository with immutable source-overlay/hash inventory.

This saves duplicate resources before production adoption. Production texture
residency, live 18/2 bank pixel parity, pair-capacity/retirement policy, real-game
GXM integration and remaining NV2A/platform coverage stay open.
