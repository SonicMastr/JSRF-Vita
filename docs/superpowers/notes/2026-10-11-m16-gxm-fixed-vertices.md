# GXM fixed-function GPU vertex qualification

`VertexMode::FixedFunction` now runs on GXM from the recorded compact typed
layout. The initial host test reproduced rejection of these layouts, full
combiners and compact default-size points. Their GPU vertex path now passes
normal and Razor device checks in both geometry pools. The game renderer
option remains gated on production qualification.

## Contract and ownership

One strict offline Cg entry implements the existing M3b section 4.4 / M5-D5
contract: row-vector world/view/projection, transformed unnormalized normals,
one directional light, packed BGRA diffuse/specular, UV0/UV1/camera-normal
texgen, optional stage matrices and untransformed UV2/3. It preserves the
existing approximate normal-matrix contract and lit zero specular. Matrices
arrive as 22 float4 rows, avoiding Cg transpose/packing ambiguity. D3D depth
converts once; the existing negative Y viewport handles image orientation.

The typed unpacker widens narrow inputs. Missing attributes use distinct
stride-zero float4 defaults in a 4 KiB immutable main-memory block; native
NV2A's all-zero stream remains separate. Position/UV W is one, normal/specular
are zero, diffuse is opaque white and default point size is one. Explicit
point size can precede another attribute; its finite/nonnegative check uses
the actual offset. Fixed point vertices remain compact instead of expanding
per draw. No new texture-image CDRAM copy or CPU vertex transform is added.

Fixed and NV2A entries share the existing 32-pair cache. Keys include typed
bindings, fragment identity and blend state; per-draw matrices/vertex flags
stay uniforms. Every fragment links against the actual vertex GXP. CPU
preflight runs before fragment patching; its moved selection vector and keys
are reused, so numeric admission executes once per draw. Fixed overflow
rejects atomically; native overflow retains the established owned CPU fallback.
The geometry slots and USSE reservations are unchanged.

## Actual evidence

Both normal and Razor full contexts pass 52 fixed submissions / 51 fixed GPU
draws per pool. Independent references cover:

- Nonsymmetric matrix rows, W=2 and ignored object W=7: the transformed quad
  centers at pixel (400,180), with the original center still opaque black.
- Unnormalized lighting with ndotl=2, explicit RGB/alpha arithmetic and clamps.
- Float1/2/3/4 color padding, BGRA diffuse/specular, missing diffuse/specular/UV,
  UV source selection, both stage matrices and camera-normal texgen.
- All four UV sets and secondary color through exact full-combiner linkage;
  UV2/3 stay untransformed while stage matrices are enabled.
- Default/explicit-size points, seven-pixel edge and actual scan-out, lines,
  indexed/generated nonzero first and repeated endpoints, source/slot poisoning.
- Thirty-two retained pairs, a rejected overflow frame with a texture create,
  unchanged resident/cache counts, and valid same-id/existing-key recovery.

The first device run correctly rendered the transformed quad but rejected the
fixture's transparent-black background expectation. `ClearOp` defaults to
opaque black; correcting that independent reference required no driver change.
Color tolerance remains 2/255, without clock/pacing/budget changes.

Full contexts pass 1,526 frames / 1,594 RHI scenes and 12,295,512 geometry bytes
per pool, including all earlier references. They retain 44 mid-scene flushes
and the 768 KiB geometry pool; vertex waits are main25/CDRAM20–21. Patcher
usage is 43,232 vertex USSE bytes and 365,192 fragment USSE bytes, within the
unchanged 64 KiB / 3 MiB reservations. Texture totals are 6,396 uploaded,
10,976 initialized and 848 preserved mip bytes, six COW images, zero residents.

Separate normal/Razor probes retain 145 preceding native/CPU cases and 24
point cases per pool, all max0/255. Mixed contexts run 51 fixed submissions
around a retained native pair: two native GPU draws still match the CPU
reference exactly after filling 32 shared pairs; a new native layout falls
back once, also exactly. Every context restores 252,706,816 user, 117,440,512
CDRAM and 27,262,976 contiguous free bytes. The original memory setting 1 was
restored/read after reboot, with only SceShell running.

Windows x86/x64 and Linux GCC/Clang each pass 155 selected cases / 1,809,804
assertions. Python bank checks pass 23 tests, with two explicit skips. Strict
verification confirms 13 fixed, six synthetic native and 140 material entries.
Normal/Razor SDK builds are warning-free. Indentation cleanup rebuilt a
byte-identical normal ELF after device qualification.

## Capture and remaining gates

Private SELF/ELF, GXP/SDB, source, probes and RED/GREEN logs are frozen in
`gxm-fixed-qualified-inputs`: 949 inventory files, SHA256
`f87df4bbc152bb0ddf36c7500651ecca27e504ba66f8ee4a0de3f8e0c8e6b767`.
The fresh frame-1,475 Razor capture covers the first fixed vertex stage:
`gxm-fixed-razor-v1.sgx`, 4,645,328 bytes, SHA256
`6d709e222dea08fbc4cf8e2251c0485f3ebf1be2958bb6548b535a9fee0501da`.
Occam loads it but GPU-model SQLite export remains unsupported; no GPU-cycle,
memory-bandwidth improvement or game-FPS claim follows these synthetic checks.

An existing private production bank has 124 candidate programs, but current
verification rejects its stale emitter identity. Regenerate/reverify it before
adoption; static candidates alone do not prove live game coverage. Production
shader/material/layout census, Console Size budgets, remaining NV2A domains,
other-platform vertices, real-game image/hash/audio/Razor/FPS validation and
whole-milestone suites/reviewer/fix/PR/merge remain open. No public
`--renderer gxm` option is enabled by this checkpoint.
