# M16 GXM mip ownership preparation

The pure texture planner now owns whole RGBA8/BC1/BC2 mip chains. The actual
diagnostic still rejects mip sampling until sampler/LOD device qualification;
this checkpoint does not establish rendered mip correctness or a speedup.

SDK `sce_texture_core/common/gxt_util.cpp` derives each physical mip from the
enclosing base dimensions, then halves the backing. UBC storage bottoms out at
one 4x4 block; linear RGBA keeps an eight-pixel pitch. Levels are contiguous,
with 16-byte alignment applied to the complete image rather than every block.
For a 9x5 four-level BC1 image, independently checked offsets are 0/64/80/88
and total storage is 96 bytes. BC2 doubles those values. RGBA offsets are
0/512/640/704, totaling 736 bytes. Logical updates halve dimensions to one and
copy only tightly packed supplied bytes, leaving physical padding initialized.

A queued update replaces one whole mip. Its COW initialization preserves the
two unchanged native ranges and zeros only the replaced level. No host RGBA
shadow or expanded compressed image is introduced. Existing image/byte budgets
and fragment ownership remain atomic; a failed proposal consumes no serial,
and a completed revision updates in place. `GXM textures` adds `preserved mip
bytes` to distinguish CDRAM-to-CDRAM preservation from source uploads and zero
initialization. Level-zero revisions preserve zero bytes, retaining their
previous upload behavior.

Two new behavior tests initially fail on the level-zero-only planner. The
corrected tests independently verify known level offsets, upload guards,
unchanged bytes in both old and new revisions, completion reuse and atomic
budget rejection/recovery. Windows x86/x64 selected tests each pass 82 cases /
6,976 assertions; Linux GCC/Clang each pass 106 / 34,738 with headless GPU skips.
Normal/Razor SDK smoke builds are warning-free. Private logs use the
`gxm-mip-*` prefix under `jsrf-m16-profile-20261010` outside the repository.

A private strict-profile Cg capability check compiles `ddx`/`ddy`, float LOD
calculation and `tex2Dlod<float4>` interpolation successfully. It is evidence
that the needed shader operations are available, not actual-RHI coverage.
Next integrate shared sampling semantics into fixed, generic and specialized
combiner shaders and native vertex pairs; qualify level selection, point/linear
min/mag, mip interpolation, bias, mirror, NPOT backing and partial updates on
the devkit. Production budgets/game parity/performance and complete NV2A
coverage remain open.
