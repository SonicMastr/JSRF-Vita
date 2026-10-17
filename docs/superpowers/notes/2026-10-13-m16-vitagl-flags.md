# vitaGL configuration and whole-work removal

The optimization target is actual JSRF on VitaGL/GLES2. Configuration changes
are grouped around a removed allocation, copy, draw, or repeated state operation.
The current [upstream README](https://github.com/Rinnegatamante/vitaGL/blob/master/README.md)
is useful for candidates, but the pinned `ed51b21` Makefile and compiled source
determine what this build implements. The private review covers all 62 Makefile
choices for 58 distinct flags. A newer README flag is not evidence that this
archive supports it: `HAVE_VERTEX_LAYOUT_CACHE` is absent from the pinned build.

The baseline already enables `NO_DEBUG=1 USE_SCRATCH_MEMORY=1`. Its archive is
`4123448ec0f47ade7d64443cf961ec6c722f77085317f6047c23ff8f921b9f86`.
The isolated draw candidate adds only `DRAW_SPEEDHACK=1`, producing
`a3c9ef26ecc0a5259d602feec6666867fb8de4e8add1295df2e88c652eef85a1`.
Thirty warning-free compile commands reproduce the baseline ELF members after
stripping debug metadata. Only `custom_shaders.o` and `ffp.o` change in the
candidate. Shader serializer/import/export machine bytes and relocations match;
the candidate still uses distinct driver/cache identity. No source or precision
change is hidden in the flag build.

## Candidates ranked by the work they remove

| Configuration or API | Actual work removed | Current decision |
|---|---|---|
| `DRAW_SPEEDHACK=1` | Client vertex staging and attribute packing/index discovery. Existing VBO vertices are already direct. | Actual CPU143 is slower in the pre-diagnostic comparison; reject default adoption. Custom Arrays ignores nonzero `first` in this revision. The tested renderer adapter advances enabled streams by `first * stride` and submits zero; indexed ranges stay unchanged. GPU fetch/pixels remain unqualified. |
| `USE_SCRATCH_MEMORY` and `vglAllocFromScratch` / `vglBufferData` | Repeated VBO allocations and potentially a staging copy when a correctly owned GPU-visible source can be bound directly. | Scratch is already enabled. `vglBufferData` aliases bytes without mapping, bounds validation or ownership. The earlier whole-frame borrowed-geometry trial removes a large logical copy but establishes no FPS gain. Keep original pool separation and completion ownership. |
| `TEXTURE_UPLOADS_SPEEDHACK=1` with mapped-source adapter | Entire temporary allocation and source memcpy in compressed hardware-transfer branches. | Strongest additional copy-removal bundle. Do not enable globally for raw FrameList bytes: require exact GPU-readable range, format/stride/mip bounds and owner lifetime until successful transfer completion. Preserve the copied path for unproved sources. |
| `BUFFERS_SPEEDHACK` | Rename allocation and preservation copy for recently used VBO SubData. | Current frame/view route uses BufferData and direct views, so this branch is not established as hot work. In-flight updates require a separate ownership proof. |
| `TEXTURES_SPEEDHACK` | Recently used texture rename/copy and last-frame tracking. | Update/free exclusion is not proved; conflicts with driver texture caching. Not an automatic bundle addition. |
| `INDICES_DRAW_SPEEDHACK` | Client-index staging. | Normal JSRF U16 element-buffer indices are already direct. Keep index conversion, bounds and lifetime behavior. |
| `INDICES_SPEEDHACK`, `SAMPLERS_SPEEDHACK` | Index-source loop; sparse sampler null guards. | Small metadata work, with U16/noninstanced and dense sampler conditions. They do not remove shader patching, sampler-object resolution or texture binding. Secondary to copies and batches. |
| Exact effective-state draw batching | Whole repeated submissions, uniform/state updates and geometry setup. | Compare actual linked program inputs and ordered geometry, with pass/clear/feedback barriers. The full-key diagnostic's 43 compatible edges out of 575 draws is conservative; the new observer measures unused-state splits before merging. No sorting or approximate state equality. |

`DRAW_SPEEDHACK=2` is the threshold-based alternative, not an extra flag to
combine with value 1. Neither pointer tests nor a successful game run establish
hardware burst overfetch safety. The SDK graphics reference names
`SCE_GXM_MAX_ATTRIBUTE_OVERFETCH`; its exact value is absent from the installed
open-source header. No experimental page margin is promoted to an SDK fact.
Driver-owned scratch allocation and frame separation stay intact in the trial.

## Remaining flag families

| Family | Reviewed flags | Why these are not the current large-work bundle |
|---|---|---|
| Primitive, depth, readback and pool shortcuts | `PRIMITIVES_SPEEDHACK`, `DEPTH_STENCIL_HACK`, `READBACKS_SPEEDHACK`, `CIRCULAR_POOL_SPEEDHACK`, `NO_CIRCULAR_POOL` | Points/lines are supported; partial rendering, readback completion and in-flight storage must remain correct. Removing backing or frame separation is not a proved optimization. |
| FBO and target allocation | `HAVE_UNFLIPPED_FBOS`, `SHARED_RENDERTARGETS=1/2` | Target orientation, sampling and scene/target lifetimes require end-to-end checks. Sharing targets does not imply safe recycling. |
| FFP math and feature switches | `MATH_SPEEDHACK`, `HAVE_WVP_ON_GPU`, `NO_TEX_COMBINER`, `DISABLE_FFP_MULTITEXTURE`, `HAVE_HIGH_FFP_TEXUNITS`, `HAVE_FFP_SHADER_SUPPORT`, `HAVE_DISPLAY_LISTS`, `ENABLE_LEGACY_PIPELINE`, `UNPURE_TEXCOORDS` | JSRF's hot path uses application shaders. Driver FFP switches do not move this application's CPU work to shaders; feature removal and new numeric shortcuts are excluded. |
| Allocation and threading | `HAVE_CUSTOM_HEAP`, `PHYCONT_ON_DEMAND`, `HAVE_WRAPPED_ALLOCATORS`, `HAVE_PTHREAD`, `SINGLE_THREADED_GC` | Change allocation/thread placement rather than eliminate demand. No new pool, stack, heap or scheduling budget. |
| Copy implementation and cache | `NO_DMAC`, `NO_CLIB`, `HAVE_SHADER_CACHE`, `HAVE_TEXTURE_CACHE` | Copy substitution does not remove a copy. Application shader caching already has exact source/driver keys; additional cache ownership is not assumed. |
| ABI and compatibility | `SOFTFP_ABI`, `SAFE_DRAW`, `SAFE_UNIFORMS`, `SAFE_ETC1`, `STORE_DEPTH_STENCIL`, `UNPURE_TEXTURES`, `UNPURE_TEXFORMATS`, `HAVE_FIXED_ATTRIBUTES`, `HAVE_GLSL_TEXTURE_SIZE`, `HAVE_GLSL_UBOS`, `HAVE_VITA3K_SUPPORT` | Compatibility features require their own contracts and can add work. `HAVE_FIXED_ATTRIBUTES` is in the newer README rather than this pinned Makefile. |
| Startup and clipping | `NO_SPLASHSCREEN`, `NO_TILE_CLIPPER`, `DISABLE_W_CLAMPING` | Splash is startup only. Removing tile clipping can add GPU work. The pinned Makefile misspells the W-clamping macro as `ISABLE_W_CLAMPING`; enabling it as written has no proved effect. |
| Diagnostics | `HAVE_SHARK_LOG`, `LOG_ERRORS=1/2`, `HAVE_PROFILING`, `HAVE_DEBUGGER=1/2`, `HAVE_RAZOR`, `HAVE_DEVKIT`, `HAVE_CPU_TRACER`, `DEBUG_GC`, `DEBUG_THREAD_SAFENESS`, `DEBUG_GLSL_TRANSLATOR`, `DEBUG_GLSL_PREPROCESSOR` | Keep CPU/GPU capture capability independent from performance flags. Diagnostic counters are not hardware GPU draw timings. |

The complete source-backed matrix and hashes accompany the private trial
package. A flag remains a candidate until the actual selected JSRF path uses it
and a whole-frame comparison supports keeping it. Small local wins do not
satisfy the stable-60-FPS goal.

## Actual CPU143 result

The warning-free game build uses 182 consistent marker-free profiling callers,
the original admission/fallback/upload algorithm and the new draw archive.
The 210-second game route completes, leaves the application absent and restores
configuration exactly. The CPU capture retains 359,328 samples and 1,362
function records; 67,024 samples resolve only to a module and 36,034 are
unresolved. The PC-sampling trace is not timed-function instrumentation.
Own SELF/ELF/source/archive/cache and 363 verified hashes are in
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v143-20261013`.

Eight uncaptured, pre-diagnostic reports at frames2161–2371 average 5.12875 FPS
versus CPU133's 5.6325, about 8.94% lower in separate warm runs. This is a
negative candidate observation, not a qualified causal effect size. Do not
adopt the flag. Observer frames2401–2403 take seconds because of diagnostic
serialization/file IO and are excluded from this comparison.

All three complete observer frames contain 575 draws, 222 native draws,
zero unknown states and exactly 43 compatible edges. The longest compatible
run is 16; no compatible array ranges are contiguous, three have an aligned
original-frame view and 43 allow bounded repacking. All 230 texture-only edges
remain different after selecting linked inputs and resolving sampler aliases.
Ignoring unused state therefore gives no additional batching opportunity in
these frames. Ordered multi-material submission is the larger next candidate;
it still requires qualified shader sampler limits, geometry repacking, exact
texture/sampler behavior, completion ownership and pixels.

## GPU timing qualification

Actual audio-active GPU141 requests group 45, high sampling, a 96 MiB ring and
stop at display frame 2430. Its raw PMON is preserved with matching SELF/ELF,
source/archive/cache and 780 verified artifact hashes under
`Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v141-20261013`.
Razor's native loader rejects correlation because it cannot identify Vertex
and Fragment Processing Job Active. **Per-draw timings are not usable yet.**
The later SGX at display frame 2460 loads with zero native errors/warnings;
GUI/replay/pixels remain unverified. These are distinct frame windows, and
capture-transfer stalls are excluded from performance claims. The native
Computer Use helper was unavailable; CLI model diagnostics are preserved.

Public `JSRF_VITA_RAZOR_GPU_TRACE` support loads HUD before GXM and cleans up
only owned modules. GPU timing builds now omit CPU PERF initialization,
automatic CPU scopes and CPU frame synchronization. Default CPU capture
behavior stays separate. The test first check failed against the mixed hooks;
all 36 Razor tests and strict ARM objects pass after isolation. This is a
workflow change, not a demonstrated fix for correlation.

Actual GPU144 uses the control archive and the public HUD lifecycle before
that isolation change. Its 180-second audio-active route completes, leaves
the application absent and restores configuration/HUD. The direct metrics
group43 request succeeds. An early ring-used query returns `0x8008C005`
(`SCE_RAZOR_GPU_ERROR_PA_NOT_AVAILABLE`, SDK master error list), before
asynchronous HUD trace start; it does not measure active trace availability.
PMON correlation still fails in the official CLI; the later SGX has zero
native errors/warnings. Matching symbols/source and 896 hashes are retained
in `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v144-20261013`.

Read-only native-loader diagnosis of GPU141 finds the first global Vertex
Processing Job Active lookup returns -1 and the constructed model has zero
metric descriptors. All ten required source-map dependencies are present in
the header. Whether the GUI initializes metrics differently from the CLI, or
the decoder loses them earlier, remains unresolved. Keep the raw PMON intact;
do not infer a missing-header-counter cause from the correlation message.
