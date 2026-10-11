# GXM resource-only submission qualification

The M16 diagnostic now accepts valid empty and resource-only frames, preserving
back-buffer contents and scan-out without adding an RHI render pass. This
checkpoint does not enable the native game's GXM renderer.

## Device findings

The failing host test rejected empty/create/update/destroy frames with
"GXM diagnostic requires a render pass". The first focused device run reproduced
that gate. Removing it retains complete frame validation before resource work.

The next device run exposed a separate presentation bug: after a green point,
the back-buffer pixel was green but the next empty frame's display pixel was
stale blue. GXM polygon mode survives scenes independently of primitive type
(SDK `gxm/context.h`). The display quad restored raster state but omitted polygon
mode, so prior point/line draws turned it into corners or an outline. Its own
pass now explicitly restores `SCE_GXM_POLYGON_MODE_TRIANGLE_FILL`.

The line display reference accounts for the existing linear presentation
sampler, scaling 480 source rows to 544 display rows. Display pixel center
y=272.5 maps to source y=239.941176: red row 239 and blue row 240 interpolate
to approximately (15,0,240,255). The measured (16,0,239,255) meets the existing
2/255 filtered reference; guest back-buffer blue is checked exactly. No filter,
pixel tolerance, pacing threshold or clock changed.

## Actual checks and traffic

Each pool accepts 14 submissions and rejects one invalid batch. Checks cover:

- Empty frames; owned create/upload after caller mutation; dropped-frame
  absorbed updates; destroy-only frames and final empty presentation.
- Sampling uploaded/updated/replacement colors after source frames are reset
  and completed geometry is poisoned.
- An invalid mip upload after a create: rejection leaves resident image/upload
  counters unchanged, and the same id succeeds in a subsequent valid batch.
- Retained back-buffer and actual scan-out after points and lines, including
  following resource-only frames with no RHI render pass.

Focused qualification in uncached-main and CDRAM pools records 14 frames,
five RHI scenes, 1,216 leased geometry bytes, zero mid-scene flushes and zero
vertex waits. The nine resource-only submissions add no leased geometry or
RHI scene. Presentation still performs its separate GPU display scene.
Texture traffic is 12 uploaded bytes, 64 initialized bytes and zero COW images;
all images are destroyed. No additional texture-image CDRAM copy is introduced.

Both normal and Razor full apps pass 1,474 frames / 1,543 RHI scenes per pool,
with 12,187,830 geometry bytes, 44 mid-scene flushes and the unchanged 768 KiB
pool. Main/CDRAM geometry pools record 25/21 vertex waits respectively.
Preceding sampler, combiner, raster, target, line and point checks remain green.
Texture totals are 6,380 uploaded, 10,880 initialized and 848 preserved mip
bytes, with six COW images and no resident images at teardown. Both contexts
restore exactly 252,706,816 user, 117,440,512 CDRAM and 27,262,976 contiguous
free bytes. Windows x86/x64 and Linux GCC/Clang each pass 153 selected cases /
1,809,721 assertions; normal/Razor SDK builds are warning-free.

## Evidence and limits

Private matching SELF/ELF, source, fixed/native/material banks and RED/GREEN
logs are frozen in `gxm-resources-qualified-inputs`: 918 inventoried files,
inventory SHA256
`cc4f21461dd676e2d8c73b8ce1ab8c9a144dcc06960ced7c693f07ec6ee90697`.
A fresh Razor capture configured at frame 1,462 covers a resource-only stage:
`gxm-resources-razor-v1.sgx`, 4,649,468 bytes, SHA256
`acf717449f662484ea5e13c3405ce052f66c5ada24023f918755b08c13c67a4d`.
Occam loads it but still reports "This model type cannot be exported" for
SQLite export. No GPU-cycle, bandwidth saving or real-game FPS claim follows.
After qualification, the devkit's original memory setting 1 was restored and
read back after reboot; only SceShell was running.

At this checkpoint, `VertexMode::FixedFunction` remained rejected by GXM admission, although
`libs/xd3d8/src/fixed_function.cpp` records it. GPU matrix, lighting and texgen
integration is the next concrete vertex gap. The native host currently selects
null, GLES2 or SDL GPU. Production shader census/budgets, broader NV2A domains,
other-platform vertices, real-game image/hash/audio/performance validation and
whole-milestone suites/reviewer/PR/merge remain open.
The later [fixed vertex checkpoint](2026-10-11-m16-gxm-fixed-vertices.md)
qualifies GPU matrices, lighting and texgen; production gates remain open.
