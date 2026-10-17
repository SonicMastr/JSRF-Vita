# M16 GPU memory placement: pinned VitaGL audit 282

GPU data filled directly for each frame belongs in CPU-uncached MAIN;
persistent GPU resources should prefer CDRAM. CPU-only preparation stays
in cached MAIN. The selected ed51 driver already gives draw scratch and
uniform uploads that MAIN preference. Its persistent shader-patcher USSE
instruction pools instead prefer MAIN. The supported public allocation
hint is `vglUseVramForUSSE(GL_TRUE)` before initialization, with the ring
side effect described below. No allocation change is adopted here. A
private driver patch and its offline build are **DEFERRED exploratory
artifacts: do not integrate or select them**. No performance gain is established.

## Evidence identity and scope

Local paths used below are exact, with these aliases:

- `R = C:/Users/jaylo/.codex/worktrees/vita-platform/JSRF Decompilation`.
- `P = C:/Users/jaylo/AppData/Local/Temp/jsrf-m16-profile-20261010`.
- `V = P/vitagl-profiling-v1/direct-const-cpu-candidate`.
- `A = P/gpu-memory282-audit` (all private output).
- `G = C:/Users/jaylo/.agents/skills/vita-sdk-reference/references/Graphics_Internals_Guide.md`.

The audited source revision is **ed51b21c2882724e81ec77dc053a7927266922c6**,
not current upstream. `V/manifest.json:2-4` resolves its source origin;
`:1116-1119` identifies the selected `V/libvitaGL.a`, SHA-256
`2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5`.
`A/audit282.py` verifies that digest and all **67** source-file hashes
against that manifest. `V/exact-build-command.txt:2` records:

```text
make -B -j4 NO_DEBUG=1 USE_SCRATCH_MEMORY=1 HAVE_DEVKIT=1 HAVE_RAZOR=1 TEXTURE_UPLOADS_SPEEDHACK=1 HAVE_CPU_TRACER=1
```

The selected compilation commands include `-Werror`. They do not enable
`CIRCULAR_POOL_SPEEDHACK`, `DISABLE_CIRCULAR_POOL`, custom heap, wrapped
allocators or on-demand phycont. CPU280's `P/gpu-only-clean280-v1/build280.sh:17-27`
selects and hashes this archive; its `jsrf-native.map:361` onward names the
actual archive members, and `build-terminal.json` records a completed build.
These are existing integration evidence, not a build or capture performed
by this audit. A shader/CPU280 source change in another session does not
change which pinned driver is described here.

Reuse [the stream-buffer audit](2026-10-12-m16-vitagl-stream-buffers.md)
and [VitaGL ownership/flag evidence](2026-10-13-m16-vitagl-only.md): scratch
removes allocation/free work, not the upload copy. The existing
`P/vitagl-bandwidth-audit/*.o.txt` disassembles an earlier installed archive;
it is useful historical evidence, **not** proof that its bytes are the
selected 2cf archive. Its hashes are retained in `A/source-identity.json`.
`A/archive-evidence/` additionally extracts and disassembles members of the
actual selected archive. `A/numbered-pinned-sources.txt` preserves the exact
source paths/lines cited here. No old benchmark or device capture is rerun.

## CPU caching, GPU caching and physical region are separate

`G:250-267` (section 2.5) recommends video memory for GPU resources and
cache-disabled MAIN for frequently CPU-rewritten GPU inputs. CPU accesses
to CDRAM have high latency; putting preparation there trades away CPU
locality. The lifetime/use rule applies to the GPU-visible payload, not to
every CPU object associated with a texture or draw.

`G:353-363,2222-2226` distinguishes the block types:

| Physical backing/type | CPU behavior | GPU behavior |
|---|---|---|
| MAIN `USER_RW` | Cached | GPU-cached; GPU cache misses snoop CPU caches for coherence |
| MAIN `USER_RW_UNCACHE` | Uncached | Still GPU-cached |
| MAIN phycont `MAIN_PHYCONT_NC_RW` | Uncached, physically contiguous | Still GPU-cached |
| CDRAM `USER_CDRAM_RW` | Uncached | Still GPU-cached |

Cached MAIN is not inherently incoherent. Its CPU-snoop path on a GPU miss
is distinct from the cost of obtaining the bytes and does not make it the
preferred streaming placement. Conversely, CPU-uncached MAIN does not
disable the GPU caches. `G:177,193-194,261-265` describes the SLC and local
DCU/TCU: vertex attributes and textures benefit from GPU reuse; VDM
commands bypass caching, and parameter-buffer writes/reads use different
policies. Thus “all block types are GPU-cached” describes available GPU
cache behavior, not a promise that every transaction is cached. Changing
`vglUseCachedMem` changes CPU block types, not these GPU data-class rules.
Neither CPU cache flushing nor placement replaces resource lifetime and
GPU completion synchronization.

## Actual pools, fallthrough and the meaning of freeRam

In the selected driver `V/source/utils/mem_utils.c:26` initializes
`has_cached_mem = GL_FALSE`. The app does not call `vglUseCachedMem` or
`vglUseVramForUSSE` (`R/libs/rhi/src/gles2/context_vita.cpp:120-140`).
At pool creation (`V/source/utils/mem_utils.c:417-500`):

- `VGL_MEM_RAM` is `USER_RW_UNCACHE` by default, with a `0xC800000`
  (200 MiB) uncached-address-range cap before page rounding.
- `VGL_MEM_SLOW` is `MAIN_PHYCONT_NC_RW`; the common-dialog pool would
  also be uncached, but this init path requests zero common-dialog bytes.
- `VGL_MEM_VRAM` is always `USER_CDRAM_RW`.
- `vglUseCachedMem(GL_TRUE)` before initialization would change the MAIN,
  phycont and common-dialog types to cached variants (`:447-485`), not CDRAM.
- Each successfully backed pool is mapped inside VitaGL (`:488-500`).
  Newlib's existing heap is also mapped (`:522-535`), without changing its
  cached backing. Existing [M15 disassembly evidence](2026-10-09-m15-memory.md)
  identifies newlib's heap as `USER_RW`.

`V/source/utils/gpu_utils.c:91-112` implements these preferences:

```text
CPU-first: MAIN -> phycont MAIN -> common-dialog -> CDRAM -> newlib (if enabled)
GPU-first: CDRAM -> MAIN -> phycont MAIN -> common-dialog -> newlib (if enabled)
```

`use_extra_mem` defaults true (`:50`). `vglMalloc`/`vglMemalign` take a
different order: newlib first, then MAIN, phycont, common-dialog, CDRAM
(`V/source/vgl.c:625-685`). Neither those generic public allocators nor
`GL_STREAM_DRAW` is a guarantee of a particular physical pool. Allocation
failure can also enter VitaGL's existing collection/retry paths
(`V/source/utils/gpu_utils.c:156-262`); this audit changes none of them.

`R/libs/rhi/src/gles2/context_vita.cpp:132` passes
`options.vita_free_ram_bytes` as `vglInitExtended`'s fourth argument.
Despite the informal “freeRam” name, it is a **remaining-MAIN threshold**,
not a renderer heap size or CDRAM quota. `V/source/vgl.c:547-570` first
queries free memory; in normal application mode it requests
`max(free_user - threshold, 0)` for MAIN, all reported free CDRAM and
phycont (zero respective thresholds), and no common-dialog pool. Pool
alignment and the uncached cap above still apply. System-app mode is
different: `:556` requests only MAIN, and when the threshold is not met it
uses `free_user_rw` itself, not zero. No hard reserve guarantee follows.

The native host's threshold remains **8 MiB**, its cached newlib heap
**64 MiB**, and the main stack **512 KiB**
(`R/host_native/vita/budget.h:7-14`, `budget.cpp:63`, `boot.cpp:538`).
The RHI default remains 16 MiB when the native host does not override it
(`R/libs/rhi/include/rhi/rhi.h:200`). No budget changes are proposed.
The first `vglInitExtended` argument of zero disables the legacy
immediate-mode vertex pool, not the separate scratch pool.

## Resource placement map

“Current” below means the verified allocator's preference and fallback,
not observed physical placement on a device. `CPU-first` and `GPU-first`
refer to the exact chains above. “MAIN” is uncached for internal pools
under the current default; external newlib fallback is cached.

| Resource | Current placement and source | Desired placement | Public VitaGL mechanism / limit |
|---|---|---|---|
| CPU draw preparation, frame arena, texture decode/upload source, compiler metadata | Cached newlib/CPU objects; driver CPU objects use newlib-first `vglMalloc` (`vgl.c:625-650`; `custom_shaders.c:600-647,1725,2236,2339`) | Cached MAIN while CPU-only | Ordinary CPU allocation; `vglMalloc` can spill into internal pools. Do not globally enable cached internal pools to tune CPU preparation. |
| Per-draw streamed vertex/index VBO payload | `R/libs/rhi/src/gles2/draw_buffers.h:23-28` calls `BufferData(..., STREAM_DRAW)`; `V/source/buffers.c:337-396` selects scratch, then copies | Uncached MAIN | `glBufferData` stream/dynamic usage plus existing `USE_SCRATCH_MEMORY=1`; `vglSetupScratchMemory` selects eligibility. Cache mode remains false. |
| Rotating scratch and overflow; temporary texture-transfer sources | CPU-first; `vgl.c:104-141,351-362`; `gpu_utils.h:49-65` | Uncached MAIN while GPU reads the completed upload | `vglAllocFromScratch`; public scratch/pool controls already exist. `pool_size=0` does not remove the default 32 MiB total divided across 3 display pools. Overflow uses CPU-first and existing dirty reclamation. |
| Default draw uniform upload pool | CPU-first 2 MiB; `utils/gxm_utils.c:26-36`; copies bound by `utils/gxm_utils.h:44-53` and `custom_shaders.c:142-149` | Uncached MAIN | Existing public uniform setters; no application mapping or separate lifetime owner. |
| Persistent/static VBO, including presentation quad | GPU-first (`buffers.c:357-384`); presentation quad is `STATIC_DRAW` at `R/libs/rhi/src/gles2/gles2_backend.cpp:142` | CDRAM preference | `glBufferData(..., GL_STATIC_DRAW)`; same fallback chain, not a residency guarantee. |
| Sampled textures, compressed/mip/cube storage and palettes | GPU-first (`utils/gpu_utils.c:323-325,350,397,467-468,573,704-717,857`) | CDRAM preference | Public `glTexImage2D`, `glCompressedTexImage2D` and related upload calls. Temporary source and persistent destination have different policies. |
| FBO color attachment | The attached texture's storage; `shared.h:1326-1380` builds a surface descriptor over it | Persistent texture in CDRAM | `glFramebufferTexture2D` attaches existing storage; an FBO name is not another pixel allocation. RHI path: `texture_store.cpp:54-67`. |
| FBO depth/stencil / renderbuffer | `framebuffers.c:412-437` sets metadata; storage is created lazily per FBO by `gxm.c:630-634`, through GPU-first depth/stencil allocation at `:492,502` | CDRAM preference | `glRenderbufferStorage` and `glFramebufferRenderbuffer`; no independent app GXM backing. The nominal renderbuffer call is not where physical depth bytes are allocated. |
| Display color/depth/stencil | GPU-first (`gxm.c:456-502`) | Display pixels must physically be CDRAM; depth/stencil prefer CDRAM | Owned by `vglInit*`/`vglSwapBuffers`. Fallthrough alone cannot prove valid display backing; `G:1451-1467` requires CDRAM for display. |
| Render-target driver bookkeeping | `gxm.c:152-160` passes `driverMemBlock = -1`; GXM allocates internally | Driver-appropriate memory, distinct from color/depth | Public FBO operations; placement cannot be inferred as CDRAM. `G:479` documents auto-allocation or an explicit uncached LPDDR driver block. |
| Compiled shader container, source, uniform bookkeeping, patcher host callbacks, GXM context host memory | Newlib-first `vglMalloc` (`custom_shaders.c:600,628,1725,3624`; `gxm.c:229-235,413`) | Cached MAIN for CPU-only host data | Public shader compile/binary/link calls; container bytes are distinct from executable USSE. `G:2025` explicitly recommends cached host context memory. |
| Patcher working buffer | GPU-first 1 MiB (`gxm.c:36,527-529`) | Driver-managed; retain current path | Public link/patcher setup; no budget change. Do not infer that all patcher host bookkeeping is GPU instruction memory. |
| **Persistent vertex/fragment patcher USSE instruction pools** | **CPU-first 1 MiB each** (`gxm.c:37-38,532-537`; `utils/gpu_utils.c:47,265-299`) | **CDRAM preference** | Supported public hint: `vglUseVramForUSSE(GL_TRUE)` before initialization, also affecting the fragment USSE ring. No public patcher-only placement selector in ed51; the manual driver patch below is deferred. |
| Fragment USSE ring | CPU-first by the same default (`gxm.c:407-408`; `utils/gpu_utils.c:289-299`) | Keep per-frame driver stream in uncached MAIN | The public USSE preference is shared with patcher pools; leave it false for the narrow candidate. Size control is separate. |
| VDM/vertex/fragment command rings | GPU-first (`gxm.c:398-404`) | Under the per-frame streaming policy, CPU-filled GPU command data prefers uncached MAIN | Public ring-size setters do not select placement. Record this remaining driver-policy mismatch; this audit does not change a second allocation class. |
| Driver's immutable default index tables | CPU-first (`vgl.c:375-378`), populated once immediately below | Persistent GPU table should prefer CDRAM | No per-table public placement selector. Documented remaining mismatch; not a second candidate. |

Thus the nominal draw/texture paths satisfy the intended split, but ed51
does not enforce it globally. Even GPU-first allocations can spill, and
CPU-only newlib-first allocations can spill to uncached pools. An assertion
that all persistent resources are physically CDRAM is unsupported without
allocation-location evidence. `vglMemFree`/`vglMemTotal` report pool totals
(`vgl.c:597-610`), not each resource's residency. No pool fallback is removed.

## Supported public control and deferred exploratory patch

The one actionable **public** placement control identified is
`vglUseVramForUSSE(GL_TRUE)` before `vglInitExtended`. **NOT SELECTED.** It routes USSE
allocations through the existing CDRAM-first allocator; it does not change
the driver archive or require application GXM calls. However, it also
changes the fragment USSE ring, so it is not a patcher-only policy control
and cannot by itself implement the strict lifetime split. Leave the
current selection/configuration unchanged pending main's review and
independent validation of that side effect. The current defaults already
give streamed vertices, indices and uniform uploads uncached MAIN.

The standing user instruction defers manual GXM intervention until draw
counts/OpenGL usage are fixed and keeps the RHI on VitaGL flags/provided
workarounds. **The following driver patch adds direct `sceGxmMap*` calls
and is therefore DEFERRED, not an approved workaround or integration
recommendation.** Preserve the patch, source, test results and archive as
exploratory evidence only; do not select, integrate or deploy them.

`A/persistent-patcher-usse.patch` changes only
`V/source/gxm.c`'s `start_shader_patcher` allocation class. Its two
persistent USSE buffers use `gpu_alloc_mapped_aligned_for_gpu(4096, size)`
and then the same vertex/fragment USSE mappings and returned offsets as
the original helpers. Each remains 1 MiB; the existing patcher owns the
same addresses, mapping, callbacks and destruction protocol. This is
internal VitaGL implementation code, but that location does not exempt
manual GXM intervention from the user's deferral. No application code
has been changed and the application continues using public GL/vgl.

The broad public `vglUseVramForUSSE` switch (`vitaGL.h:1294-1295`,
`vgl.c:151-153`) is deliberately not used as the candidate: it controls
both persistent instruction pools and the fragment USSE ring. The narrow
patch preserves the latter's CPU-first helper, global default and
allocation ordering elsewhere. In the exploratory source, direct frame uploads, scratch rotation,
copy counts, shader behavior, zero CPU vertex fallback and all application
ownership/synchronization are unchanged by this private driver patch.

The new policy consumes up to **2 MiB more of the existing CDRAM pool**
when both pools have space, and correspondingly less MAIN. It adds no
capacity. That redistribution could make another GPU allocation spill;
memory peaks, shader stability and performance remain device questions.
Existing CDRAM-first fallthrough and collection remain intact. A changed
archive has a new full driver/cache identity; do not represent it as 2cf
or change public archive allowlists to bypass identity checks. Its new
cache identity would require independent cache and runtime validation;
the offline allocation test does not establish that compatibility.

## Verification and handoff boundary

`A/audit282.py` compiles the actual extracted baseline and candidate
`start_shader_patcher` functions with the actual CPU/GPU allocator ordering
and USSE helpers. Heap/SDK boundaries are mocks. Under host GCC 13.3,
warnings as errors, the desired placement test first fails on the baseline
(exit 1), then passes on the candidate (exit 0). It checks CDRAM preference
when MAIN is also available, all five pool fallthrough choices, mapping
offset propagation, buffer sizes, callbacks and unchanged MAIN preference
of the fragment USSE ring. This tests allocation decisions, not a Vita
cache controller or real out-of-memory recovery.

`A/build282.sh` builds only `A/candidate/libvitaGL.a` with the selected
flags and installed VitaSDK GCC 15.2, with `-Werror` and no diagnostic
suppression added. The build succeeds with no warning/error diagnostics.
Candidate SHA-256:
`85cbfd9e07b529e360de6c10f0992200fb35cf93eaf5685001deeb8e9d03bab2`.
`A/finalize282.py` reuses the prior archive audit's ELF function/relocation
decoder: after stripping debug information from private comparison copies,
**29/30 archive members match exactly**. Only `gxm.o` differs; within it
only `start_shader_patcher` differs in exact emitted bytes/size/named
relocations. All **66 other source files** match the selected manifest.
See `A/test-results.json`, `archive-comparison.json`,
`function-comparison.json`, `candidate-build.log` and `sdk-graphics-excerpts.txt`.

**Status: DEFERRED / NOT ADOPTED / NOT SELECTED.** No product code,
installed driver, shared build, device, download, budget,
CPU280 integration or collision281 work is changed. No application/full
suite or device qualification is claimed. Main can review the current
facts and supported public hint first. Reconsidering the exploratory
patch requires the user to lift the manual-GXM deferral. Any later
changed-driver adoption needs its own driver
identity, normal build checks, allocation headroom/residency observations
and matching scene/image/audio/zero-fallback validation. No FPS or bandwidth
improvement is inferred from this audit.
