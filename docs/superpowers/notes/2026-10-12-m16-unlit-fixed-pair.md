# Unlit fixed pair experiments

The packed opaque material has no diffuse attribute and receives the fixed
shader's default opaque white. The existing certificate already requires
unlit FixedFunction vertices, UV0/UV1 without texture matrices, finite input
bounds, safe positive clip w and opaque texture chains. Keep that certificate,
original transforms, RGBA, blending and shared eight-variant/32-native-pair
budgets. These experiments remain private pending actual JSRF qualification.

## Fragment-only result

The default-white fragment replaces only body reads of `frag_diffuse` with
`vec4(1.0)`, retaining varying declarations and their order for vitaGL pairing.
Its 64 perspective RGBA cases pass 654 assertions; the exact production-pair
warmup passes 662. Actual vitaGL Cg/GXP reports estimate 10 to 8 fragment
cycles and 8 to 4 primary attribute registers, with two texture reads on both
sides. Estimates are not measured GPU durations.

Actual CPU v49 completes 50 virtual seconds with 86227 GPU / 9575 CPU draws,
11000 opaque draws, unchanged guest peaks and no pending/attempted shader
plans. Its own named PC export has 224658 samples over 568.406 ms and 1253
resolved functions. Garage windows 2821/2881/2941 are 15.12/15.42/15.24 FPS,
versus 15.02/15.33/15.17 in v47. No meaningful whole-game gain is established;
this fragment-only candidate is not adopted.

GPU v50 completes with the same counts and peaks. Uncaptured 2881/2941 windows
are 15.31/15.22 FPS; capture-affected 2821 is excluded. Its own 15329752-byte
SGX loads with zero native data errors/warnings. GUI/replay remains unverified.
An earlier title-transition PC capture in this run requests 500 ms after frame
2101 and finishes before the later display-3060 SGX. It retains 35307 samples
over 568.253 ms and 881 resolved functions, but 12921 samples are unresolved.
It does not establish the later worst-title frame cost or timed PFT durations.
The launcher exits at Razor's breakpoint; run-for completion, application
absence and exact configuration/HUD restoration are recorded independently.

Warm the exact production pair in a separate bounded app before gameplay.
This avoids a full cold route merely to discover one new shader. The ordinary
framed driver/source/profile/checksum cache validates the pair; no cache file
is synthesized and no shader-plan or live-program budget is enlarged.

## Compact fixed vertex probe

For the same certified class, the private vertex body keeps the original
`world_view_proj * vec4(in_position.xyz,1.0)` transform, GL y/depth conversion,
UV0/UV1 and point size. Lighting and coordinate-generation branches are
known inactive. The fragment never reads specular or UV2/UV3. Declaration
order and attribute bindings remain unchanged; other classes retain the
original vertex program. FLOAT4 position w is ignored as in fixed.vert.glsl.

Sixteen 8x8 image comparisons pass 4157 assertions, covering FLOAT3/FLOAT4,
perspective w, reflection, shear, translation and depth. Each image contains
rendered pixels; every RGBA byte stays within 2/255 of the original fixed
vertex program. Actual GXPs estimate 124.25 to 24 vertex cycles; the same
8-cycle fragment is linked on both sides.

A separate device cost probe uploads synthetic vertices and compiles before
timing. Each of nine alternating rounds measures five DrawArrays calls of
12288 distinct vertex indices, with ReadPixels completion included. Degenerate
triangles produce no fragment fill. The identical-source RED control measures
11279/11504 us (-1.9949%) and fails the unchanged 5% gate as expected. GREEN
measures 11959/8619 us (27.9288%) and passes. Core-0 affinity readback is exact;
end readbacks are ARM 333 / GPU 111 MHz, with no clock setter. This is complete
draw-and-readback cost, not an exclusive GPU duration or game frame-time gain.

Actual compact-pair CPU v51 and separate GPU v52 complete fifty virtual
seconds with unchanged 86,227 GPU / 9,575 CPU / 11,000 opaque draws and guest
peaks 100,737,024 reserved / 93,237,248 committed bytes. Configuration readback
is exact, applications are absent and v52 restores the HUD configuration.
The game process exit code is unobserved. CPU v51 supplies 226,098 PC samples
over 558.247 ms, 1,249 resolved functions and 7,400 unresolved samples. Its
native export is clean and matches its own SELF. These are sample shares,
not timed function durations.

Garage windows 2821/2881/2941 are 15.21/15.36/15.27 FPS. Separate GPU v52's
capture-affected 2821 window is excluded; 2881/2941 are 15.37/15.27 FPS.
Neither establishes a material frame-rate gain over outlined-store v47.
The candidate remains private. CPU ELF text grows 568 bytes; data/bss stay
unchanged. The 15,361,944-byte SGX loads with zero native errors/warnings;
GUI/replay remains unverified. Its SHA-256 is
`56cab787f2d4084cfee6244a7ec7934242c457137be4907c181b62556f583b98`.

Sources, own binaries, emitted Cg/GXP, raw CPU/SGX, shader cache, qualification
reports and hashes are indexed under Desktop/jsrf-razor. V51's cache is copied
after v52 with explicit provenance. Production memory, protected images/hashes/
audio, full coverage and stable 60 FPS remain open.
