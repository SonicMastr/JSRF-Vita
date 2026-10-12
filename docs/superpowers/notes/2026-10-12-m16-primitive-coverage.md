# Remaining NV097 primitive assembly

## Contract and implementation

M3b facts §9 maps Xbox primitive types1..10 directly to NV097 BEGIN_END.
The recorder previously skipped3 LINELOOP,9 QUADSTRIP and10 POLYGON. M16's
primitive amendment now converts them to owned indices: closed line strips,
paired quad triangles and convex polygon fans. Assembly order follows
[OpenGL1.3 §2.6.1](https://registry.khronos.org/OpenGL/specs/gl/glspec13.pdf).
Quad-strip winding is `(i,i+1,i+3,i+2)`; the established quad diagonal remains.
Incomplete loops/quads/polygons draw nothing and do not count as skips.

Input positions remain32-bit until mapped through the source U16 index and
rebased. The earlier fan/quad implementation narrowed positions first, which
could repeat early input entries after position65535 in a long indexed draw.
Vertex index65535 remains valid; an index-list length above65536 does not
imply vertex addresses above65535. Non-indexed conversions still validate
the U16-addressable vertex span before generating indices.

Indexed/non-indexed/UP/immediate draws share the conversion. Experimental
owned NV2A recording compacts afterward without changing index occurrences
or vertex bytes. Delayed CPU lowering accepts these owned payloads.

## Raster-state limits

These new topologies require smooth shading; quad strips/polygons additionally
require solid front/back fill. Flat shading and non-solid fill are explicitly
warned/counted as `SkipReason::State`, pending an RHI contract for provoking
vertices and boundary edges. Slot/value evidence is M3b facts §5/§7. Existing
topology state behavior remains unchanged. Nonconvex polygon behavior and
arbitrary nonplanar interpolation are unqualified. Recognition of every
NV097 topology does not establish complete NV2A raster-state coverage.

## Verification

The first four recorder tests fail because each new topology records zero
draws; the state test separately fails because all five requests report `prim`
instead of `state`. The fixture's fake default table now includes the verified
SMOOTH value because the recorder reads SHADEMODE. After implementation,
197 xd3d8 cases/244,703 assertions pass on the quick x64 development build,
including all existing cases. The build is warning-free. The full Vita build
through `scripts/vita_build.sh`, including the user's translation and SELF,
also completes warning-free.

`JSRF-Razor-GLES2-primitive-pixels-v1-20261012` is an actual-device synthetic
qualification with frozen public converter sources and matching SELF/ELF.
Six indexed/non-indexed shape cases render18 full640x480 frames. Each compares
converted native-GPU output against independently specified topology and
owned CPU fallback. Assembly RGB error is0/255; GPU versus CPU is at most
2/255. Every scene asserts more than300 colored pixels, so blank images
cannot pass. Immutable original arena bytes remain unchanged. The backend
confirms12 GPU draws and zero fallback decisions; six additional draws are
the explicitly pretransformed CPU reference. All614,538 assertions pass.
Private sources, libraries' identities, logs, binaries and qualification are
under the desktop `jsrf-razor` folder; no assets or generated code are committed.
The compiler wrapper observes vertexO1/fastmath0/precision0 and
fragmentO1/fastmath1/precision0 without overriding the context's arguments.

This probe qualifies assembly and GPU pixel equivalence in the tested domain.
It does not measure JSRF FPS or transfer bandwidth, qualify unsupported raster
states, or replace actual-game capture/hash/image/audio and production-memory
gates. Actual JSRF v31 on source `9802b87` subsequently reaches guest frame2998
and run-for elapsed, with GPU86,227/CPU9,575 and unchanged guest arena peaks
100,737,024 reserved /93,237,248 committed bytes. Configuration readback matches
exactly and the device has no remaining application. Its garage PC trace has
49,097 samples over541.055ms, clean native export and matching SELF symbols.
PC samples do not establish timed PFT timeline functions. Garage observations
remain1.72–1.73fps; this is not a production FPS gain or complete raster proof.
Raw `CPU-early-garage/cpu.rzr`, its own SELF/ELF, source, loader diagnostics and
hashes are in `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v31-20261012`.
