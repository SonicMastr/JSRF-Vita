# Contiguous depth and vertex-ring storage

The generated-only `-Os` candidate reduces the native load model by five MiB
and passes 2,998 actual-Vita guest records against the longer Windows-native
reference. That establishes the measured route's guest-state parity, not GPU
pixels or a speed improvement. Its original GXM context model still fails an
explicit eight-MiB ordinary-main reservation in both geometry pools.

## Allocation and layout

The graphics memory guide and installed `gxm/memory.h` permit writable mapped
LPDDR2 surfaces and 4-KiB-aligned GPU mappings. The kernel contiguous pool has
an additional size restriction. An actual Console Size probe rejects 4, 64 and
256 KiB, 1,536,000 bytes and 1.5 MiB with `0x80020005` (`INVALID_ARGUMENT`). It
accepts one-, two- and three-MiB blocks at MiB-aligned bases, and every request
restores memory exactly after free or rejection. Therefore the mapped allocator
rounds contiguous requests to MiB blocks, retaining its checked size arithmetic.
Ordinary main and CDRAM alignment stay unchanged.

Move the back-buffer depth allocation to CPU-uncached contiguous main memory.
Its DF32/S8 layout still requires 1,536,000 bytes: 640×480 floats, followed by
the stencil bytes at offset 1,228,800. Kernel rounding gives it a two-MiB mapped
block. The surface format, pitch, plane offset, force-store/load history and GPU
completion-before-unmap lifetime remain unchanged. It adds no staging copy or
CDRAM transfer.

Depth relocation alone lets the CDRAM geometry configuration hold the eight-MiB
reserve and render/reuse all 230 images, but main geometry still fails. Move the
existing two-MiB vertex ring to the same contiguous area, without changing ring
size or GPU-readable/writable mapping. The installed SDK `gxm/context.h` and
VitaSDK `psp2/gxm.h` agree on its two-MiB size. Other rings and the vertex USSE
pool stay in ordinary uncached main memory.

Total reserved contiguous storage is seven MiB: three for fragment USSE, two
for depth and two for the vertex ring. The smoke app checks that exact charge;
the allocation error identifies bytes and pool, and memory logs retain signed
counters. This is a pool-placement change, not a reduction in the total bytes
reserved by those resources.

## Actual device checks

The normal and Razor candidate probes both hold an actual eight-MiB ordinary-
main block throughout texture creation, drawing, overflow rejection and reuse
in both geometry pools. Each uses a 64 MiB heap, 512 KiB main stack, 161 MiB
guest reservation and 13,828,096-byte loaded-footprint shadow. The normal/Razor
probe load model remains 851,968 bytes; together the executable and shadow model
the candidate's 14,680,064-byte native load footprint. PT_LOAD rounding to 64 KiB
remains a conservative model assumption, not a loader-granularity claim.

Before context creation the reported user balance is 11,534,336 bytes. After
context creation it is 7,340,032 with main geometry or 8,388,608 with CDRAM
geometry; contiguous memory remaining is 19,922,944 bytes. The successful
eight-MiB allocation is the reserve evidence; the query alone does not prove
allocatable capacity. Each probe renders image 230 beyond the former four-MiB
limit, retains 21,186,560 image bytes, uploads exactly 1,024 bytes, rejects
pressure atomically and adds no upload on reuse. All memory totals restore
exactly after drained teardown, including the held reserve.

Normal/Razor full suites each pass 1,588 frames / 1,654 scenes per geometry pool,
with the existing pixel, sampler, raster, target, resource, point, line and fixed
vertex references. Texture counters remain 6,412 uploaded / 11,040 initialized
bytes, six copy-on-write revisions and 848 preserved mip bytes. Separate normal/
Razor native probes retain 145 GPU/CPU cases per pool at max 0/255 error, 24 native
point cases and mixed fixed/native pressure/recovery. These use the synthetic
six-program bank; live 18/2 output qualification remains open. SDK and probe
builds are warning-free. No comparison tolerance, clock, heap or reserve is
reduced.

## Adoption gates

A matched pair of Razor-enabled, no-hash null-renderer trials completes the
same 50 virtual seconds from the identical warm snapshot at 333 MHz. O3 takes
125,096 ms and generated-only Os takes 131,052 ms, excluding staging. Each
includes profiling, so the approximately 4.8% longer Os execution is an
observation of this pair, not a production regression estimate or repeat-run
confidence interval. Late-title captures last 5,015.0 / 5,019.1 ms; early-garage
captures last 4,120.8 / 4,655.0 ms. Their different wall intervals and progress
prevent treating raw sample totals as equal-duration work.

The Os early-garage sample shares include 4.76% in `store32` and 3.72% in
`note_write`; O3's top-function table has neither separate helper. Os late-title
shares are 2.60% and 1.92%, respectively. This is consistent with size-oriented
inlining decisions, not proof of inclusive cost. The existing CPU vertex kernels
remain prominent in both builds. Reports retain unresolved, ambiguous and
module-only counts; scheduler time is separate from PC samples. Both captures
bind their own SELF digest and runtime module segments. Do not adopt Os as a
speed improvement from these results. Its memory benefit remains a candidate
requiring a better hot-helper/code-density balance and repeat qualification.

The fresh full-suite Razor SGX is 4,649,424 bytes, SHA256
`3ab3a5b99118a83a8721cb4b3b649ea793811637cb7f057bc9005be512d3af70`.
Occam loads it but rejects GPU-model export. No GPU timing or bandwidth claim
is derived from that capture.

This admits a standalone startup/resource model with the smaller code candidate,
not the complete native-game GXM host. Production stays at its current compiler
flags and default four-MiB / 128-image diagnostic texture budget. The longer
`-Os` null-renderer trial passes all 2,998 guest records, but the profiled pair
does not establish a performance win. Actual live-bank memory/pixels and
complete-host GXM testing are still required. Other NV2A domains/platforms and the milestone's full suites,
whole-branch review and PR/merge remain open. Generated probes, banks, game hashes
and binaries stay private.
