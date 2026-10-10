# The GLES2 backend and vitaGL: deviations, facts and open problems

The OpenGL ES 2.0 backend (`libs/rhi/src/gles2/`, spec M13 §3, M15) draws what the SDL GPU backend draws, on a desktop's ES 2.0 driver through SDL3 and on the PS Vita through vitaGL. Every GPU scene in `tests/rhi/test_sdlgpu.cpp` runs on both backends. This note records where the GLES2 backend differs, the facts about vitaGL it depends on, and what is still open. Smoke startup has now run on the devkit; the scene and native game remain unverified (device findings below).

## 1. Deviations from the SDL GPU backend

- **Bump-mapped mip selection.** GLSL ES 1.00 has no sampling with explicit gradients, so a BUMPENVMAP stage uses the derivatives of its offset coordinates, not those of its base coordinates (spec M5 §2.2). Only the mip level a bump-mapped stage reads can differ. Source: `shaders/combiners.frag.glsl`.
- **Samplers are shared between stages.** GLES2 keeps sampling state in the texture, not in a sampler object. If two stages of one draw bind the same texture with different samplers, both sample with the later stage's. Source: `texture_store.h`.
- **No `GL_TEXTURE_MAX_LEVEL`.** A texture whose mip chain stops before 1x1 would be incomplete under a mipmap filter and sample black. It therefore samples level 0 only. Source: `gl_formats.h`, `gl_min_filter`. Restoring mipmaps on such textures is M16 work, for example by uploading the missing levels.
- **LOD bias** goes through `texture2D`'s bias argument, since GLES2 has no sampler parameter for it.
- **Depth targets are D24S8 renderbuffers** (`OES_packed_depth_stencil`). This is fine because a depth target is never sampled (`texture_table.h`).
- **The present.** The 640x480 back buffer is drawn into the display's largest centred 4:3 rectangle: 725x544 at x = 117 on the Vita (`present_rect`). The SDL GPU backend presents through its own swapchain.
- **The swap does not wait** for the display on the desktop (`context_sdl.cpp`). With a waiting swap, `jsrf.exe --renderer gles2` read 40 fps at the title against the host's own 59.94 Hz pacing.

## 2. vitaGL facts the backend depends on

All are read from the `libvitaGL.a` that VitaSDK installs (`/usr/local/vitasdk/arm-vita-eabi/lib/libvitaGL.a`), by extracting its objects with `arm-vita-eabi-ar x` and disassembling them with `arm-vita-eabi-objdump -dr`. `gles2/gl_driver.h` holds the traits that follow from them (`kVitaGlDriver`), and `tests/rhi/test_gles2_driver.cpp` checks the startup decisions.

| Fact | Object | What the backend does |
|---|---|---|
| `glGetString(GL_EXTENSIONS)` is a fixed list, `GL_AMD_compressed_ATC_texture` ... `GL_WIN_phong_shading`, without `GL_EXT_blend_minmax`. Yet `glBlendEquation` accepts 0x8006-0x800B, which includes GL_MIN and GL_MAX. | `get_info.o`, `blending.o` | Requires the extension only from a driver that lists it (`DriverTraits::advertises_blend_minmax`). |
| `glPixelStorei` accepts only `GL_UNPACK_ROW_LENGTH` (0x0CF2). The alignments set `vgl_error = 0x500`. | `textures.o` | Never calls it. The default alignment of 4 suits every transfer: an RGBA8 row is 4 bytes a texel, compressed uploads ignore it, and the probe reads 640-texel rows. |
| `glDisable(GL_DITHER)` (0x0BD0) falls into the same error branch. | `misc.o` | Skips it (`accepts_dither`). vitaGL does not dither. |
| `glGetError` returns the one stored error (`vgl_error`) and clears it. A refused call therefore fails whichever step checks next. | `get_info.o` | `Gles2Backend::drain_errors()` runs after each call a driver may refuse. |
| `glGetUniformLocation` renames only `texture`, `Texture`, `matrix`, `Matrix` and `sampler`. Every other name goes unchanged to `sceGxmProgramFindParameterByName`, which knows an array only by its bare name, so `"rgb_inputs[0]"` is -1. `glUniform4fv` silently ignores -1. | `custom_shaders.o` | Looks arrays up by bare name (GLES 2.0 §2.10.4 accepts it). Program creation fails, naming the uniform, when any uniform a program reads is -1 (`missing_uniform`). |
| A uniform location is a negated pointer (`negs r0, r2` in `glGetUniformLocation`), so a valid location may be negative. | `custom_shaders.o` | Tests a location only against -1. |
| `glGetIntegerv(GL_MAX_FRAGMENT_UNIFORM_VECTORS)` returns the constant 16. It sits in the 0x8DF8-0x8DFD jump table, next to 128 vertex vectors and 8 varyings, and is not the SGX's limit. | `get_info.o` | Checks the limit only on a driver that reports it (`reports_fragment_uniform_limit`). On the Vita, a program whose uniforms do not fit fails in vitaShaRK's compile, and that log names the program. |
| `glFramebufferRenderbuffer` purges the framebuffer's GXM render target on every attach (`frame_purge_list`). It keeps only the renderbuffer's stencil flag. `glRenderbufferStorage` allocates nothing. | `framebuffers.o` | A depth buffer that a target's framebuffer attaches anew counts as unwritten, so the pass clears it (`DriverTraits::keeps_depth_across_attach`, `TextureStore::bind_target`). |
| `vglGetProcAddress` knows every entry point in `gl_api.h`, `glGetIntegerv` included. | `lookup.o` | Loads them as on a desktop. |

Two things about depth on vitaGL are not yet confirmed on a device:
- **Depth storage looks per framebuffer.** The renderbuffer seems to carry no storage, which would put the depth storage in the framebuffer's render target. If so, a depth texture shared by two colour targets does not carry its contents from one to the other, as D3D's would. Take target A, then target B, then A again, with no new attach: A shows its own last depth, not B's. The game clears depth at the start of its passes, so this should not show.
- **The back buffer's depth is attached once,** at creation, so it never meets the purge.

### M15 program-binary API check (2026-10-09)

The installed `libvitaGL.a` (SHA-256 `11e733b57b5cb486ea77d7d9e180ec6ab0fcf976f3e549059e0f5404d227c2a1`)
exports `glGetProgramBinary`, `glProgramBinary` and `vglGetShaderBinary`.
`vitaGL.h` declares both program calls and `GL_PROGRAM_BINARY_LENGTH` (`0x8741`).
This is static evidence from `arm-vita-eabi-nm` and `arm-vita-eabi-objdump -dr`, not a device run.

In `custom_shaders.o`, `glGetProgramiv` at `0x47C4` branches on `0x8741` to
`0x4972`, which calculates the serialized program's byte count. `glGetProgramBinary`
at `0x4558` writes program metadata and two serialized shaders into the caller's
buffer; it uses neither the incoming buffer size nor the binary-format output
pointer. `glProgramBinary` at `0x7A3C` reads the payload without using the incoming
format or length. The cache must query and allocate the complete export size and
validate its own stored payload before loading it; the usual GL size and format
checks cannot be assumed. Whether export and reload reproduce the rendered
program remains a device check in M15.

The installed export starts with the highest attribute index, then copies
128 bytes of attributes: 16 `SceGxmVertexAttribute` records of eight bytes each
(SDK `psp2/gxm.h`; `glGetProgramBinary +0x1A..0x30`). At offset 132 it writes
a length-prefixed vertex shader, followed by a length-prefixed fragment shader.
Each shader starts with a matrix-uniform count and that many four-byte parameter
indices; the rest is the GPU program (`unserialize_shader +0x16..0x22`). The
installed build has no extra sampler-size metadata in this serialization.
The matching [upstream serialization source](https://raw.githubusercontent.com/Rinnegatamante/vitaGL/master/source/custom_shaders.c)
explains the layout, but its compile-time options can change it; the archive
disassembly remains the authority for this build.

M15's cache record v1 uses an eight-byte `JSRFPB01` marker, four little-endian
32-bit words (driver length, exact source identity length, binary length,
reserved zero), then an eight-byte binary checksum. Driver, source and binary
follow. The key and checksum use [FNV-1a 64](https://datatracker.ietf.org/doc/html/rfc9923).
The record keeps exact source/driver bytes, so a hash collision misses rather
than importing another program. A 4 MiB binary/256 KiB identity cap and exact
record length reject oversized, partial or appended records. Framing validation
bounds the two shader lengths and matrix tables before any device import.
The Vita loader also checks the GXP marker, declared size, parameter table,
terminated parameter names and matrix indices before `sceGxmProgramCheck` and
the stage-type check. Header offsets (size at 8, parameter count at 36, relative
table at 40), the 156-byte header and 16-byte parameters come from
[Vita3K's GXP structures](https://raw.githubusercontent.com/Vita3K/Vita3K/master/vita3k/gxm/include/gxm/types.h).
This bounds metadata used by the importer; it is not a GPU instruction verifier
or authentication of arbitrary shader files. The cache is the application's own
export, with an accidental-corruption checksum.

`program_cache_vita.cpp` loads from `ux0:data/jsrf/shaders/`, checks the record
and SDK program, then imports. Missing/rejected/import-failed entries compile
the exact source instead. Exports query the complete size, validate the result,
write a closed temporary file and rename it. Failures leave the compiled program
active. The driver identity includes the linked archive's SHA-256; CMake enables
the parser only for the archive above. A different archive compiles from source
until its serialization has been checked. The source identity includes both
shader texts and attribute bindings. Cache hits, rejections and writes log their
paths. Device export/reload rendering remains Task 9 verification.

### M15 temporary upload-pool alignment (2026-10-10)

The archive identified in §2 has `vgl_reserve_data_pool` in `vgl.o` at
`0xAA8`. It returns the current pool pointer and advances it by the requested
byte count (`0xABC..0xAC6`) without rounding. Pool overflow allocates an
individually 16-byte-aligned block and records its original pointer in the
frame purge list (`0xACC..0xAF8`). `gpu_utils.o`'s compressed POT upload
reserves temporary bytes at `0x551E`, copies source bytes, then calls
`sceGxmTransferCopy` at `0x5562`; the RAW128 path similarly reserves at
`0x5752`. Device diagnostics confirm that preceding allocations can leave
these transfer sources eight bytes off the required 16-byte boundary.

For this verified archive only, the Vita link wraps external references to
`vgl_reserve_data_pool`. It reserves 15 extra bytes and returns a 16-byte-
aligned interior payload; the original pool still owns and reclaims the
original allocation. Checked request addition prevents integer overflow;
failed allocation remains null. The unit regression uses a skewed byte pool,
mixed allocation sizes, payload preservation, exhaustion and overflow.
A standalone device probe that inserts eight-byte reservations reproduces
17 transfer-source alignment errors before the wrapper and zero afterward.
Both logs reach `completed`; their psp2run listeners time out, so these are
upload-return observations, not successful launcher-exit records. The 42
small-mip transfer-width errors remain a separate defect: this archive
divides compressed mip width/height by four without a minimum of one block.

### M15 vertex-program layout growth (2026-10-10)

The `native-vertex-watch` devkit run wraps the actual
`sceGxmShaderPatcherCreateVertexProgram` and release calls. In the fixed
program's otherwise identical 32-byte vertex layout, enabled attributes
carry offsets 53,700/53,712/53,724 on one draw and 14,128/14,140/14,152 on
another. `custom_shaders.o` calls the patcher at `0x2C42`; the small VBO
offsets enter its `SceGxmVertexAttribute.offset` fields. All 3,597 frames run
and exit 0, but the final sampled count reaches 3,546 distinct argument
hashes and 6,841 failed creates. Failures return `0x805B0023`,
`SCE_GXM_ERROR_OUT_OF_VERTEX_USSE_MEMORY` (installed SDK and Graphics guide).
No vertex releases occur before process shutdown. Hash counts are diagnostic
lower bounds, not proofs against hash collisions.

The Vita backend now uploads each draw's vertex and optional index range to
separate draw-relative buffers with `glBufferData`. Enabled attribute offsets
are layout-relative; index offsets retain `first * 2`, and DrawArrays retains
the original first vertex. `buffers.o` preserves replaced storage in its
frame purge list, so queued GPU commands keep their data. The desktop retains
its single frame buffer. `vglVertexAttribPointerMapped` is unusable here:
this installed archive's function at `0x8708` returns immediately. Tests
verify exact payload bytes across relocated indexed and non-indexed draws.
The fresh device run completes all 3,597 frames and exits 0, reaching a final
sample of 138,240 create calls, 17 distinct layouts and zero failed creates.
The console has no vertex USSE allocation errors. This run still has the
separately repaired mip-tail errors. Subsequent corrected protected images
and the production bounded-storage route establish opening-route rendering
(device-validation and performance notes).

### M15 compressed mip-tail transfer repair (2026-10-10)

`gpu_utils.o` at `0x5534..0x5562` divides the mip dimensions by four and
passes RAW64, linear source, swizzled destination, zero coordinates, no
color key, sync object or notification. The RAW128 path does likewise.
For sub-four-pixel axes this produces zero, although one compressed block
still exists. Only the verified archive's external transfer references are
wrapped. Such zero-axis copies use at least one block, correct an undersized
source stride, and write the mip destination pointer supplied by the driver.
Other transfers retain every original argument and call GXM normally.

`texture_swizzler.o`'s scalar recurrence (`SwizzleTexData64Bpp`,
`0x11E..0x166`, and its RAW128 counterpart) reduces to consecutive block
addresses when the minimum dimension is one. The repair handles only these
one-axis tails. Before CPU writes, it calls `glFinish` (`gxm.o`, `0x111C`,
ends the current scene and calls `sceGxmFinish`), then
`sceGxmTransferFinish` for the independent 2D pipeline. A failed wait returns
its error without writing. Desktop tests check odd pointers, canaries,
source padding and both block sizes. A shim compiles the actual wrapper and
checks GPU wait ordering, failed-wait preservation and independent guards
with exact argument delegation. SDK builds pass with warnings as errors.
The standalone device probe eliminates all 42 prior small-mip transfer-width
errors and exits 0. It compares patterned BC1/BC2 bytes in the actual mapped
texture storage: four square tails (1x1/2x2) and eight rectangular cases
(1x16, 2x32, 16x1, 32x2) all match. Its console has no GXM error reports.
These are upload-byte checks, not assertions about sampled image pixels.

### Compressed upload lifetime (2026-10-10)

The installed `gpu_utils.o` compressed uploader calls `vgl_realloc` for
higher mip levels before submitting `sceGxmTransferCopy`. These 2D writes
are asynchronous; there is no normal-mip transfer drain in that path. Two
fresh live native launches stop in kernel mspace reallocation reached from
this uploader. A private before/after `sceGxmTransferFinish` experiment
passes title loading and renders the animated logo, then reaches a separate
CPU frame-arena allocation failure. This supports a lifetime defect without
proving every corruption byte's origin.

The SHA-256-gated compatibility layer now wraps `glCompressedTexImage2D`,
completing earlier writes before the driver's allocation can change, and
completing the new write before its source can be released. All GL arguments
pass through unchanged. A failed wait prevents subsequent uploads, and the
backend returns its SDK status through the native host's persistent log and
controlled exit path. The lifetime regression fails without the waits and
passes with them. An actual-wrapper shim fails both wait-error paths before
the propagation fix and passes them afterward, including argument retention
and suppression of later uploads after an error.
Final review also finds a composed error path: outer-before succeeds, the
mip-tail repair's inner wait fails, and outer-after succeeds. The installed
uploader returns void and ignores the inner status. A shared first-error
recorder now retains that failure across both wrappers; success or a later
different error cannot overwrite it, and later uploads remain suppressed.
The actual composed-wrapper test fails this path before the fix, then passes
the repaired path, unchanged destination bytes, later suppression, successful
copy and distinct inner/outer errors. All eight SDK-shim tests pass on MSVC
and Linux GCC. This is an error-path regression, not an induced device fault.
The successful ordering used in the completed production baseline is unchanged.
The rebuilt SDK package passes warning-free and its fresh null-renderer route
exactly matches all 3,597 PC reference lines (device-validation note).

## 3. Device constraints and remaining work

1. **Opening-route validation is complete.** The smoke scene and controls run through TMServer. Corrected native GLES2 completes the protected opening route and matches all 3,597 PC reference hashes after the CPU, packed-vector, vertex-layout and texture-transfer fixes. The bounded queue/single-pacer production package renders all 3,597 frames and exits normally; the latest error-propagation package separately passes full null-renderer parity. Other levels, a separate retail Vita and physical audibility remain unverified. See the device, memory and performance notes for observed limits.
2. **The translator's limits.** vitaGL translates GLSL to Cg with macros: `vec4` to `float4`, `mix` to `lerp`, `texture2D` to `tex2D`/`tex2Dbias`, `mod` to `fmod`, `fract` to `frac`, and `s`/`t` to `x`/`y`. SceShaccCg then compiles the result at run time. The sources avoid the identifiers the translator rewrites and Cg's keywords, and they declare no mutable globals. `glslangValidator` checks the GLSL in `scripts/vita_build.sh`, but nothing checks the Cg. The combiner program's 8-stage loop, about 60 vec4 uniforms and chains of `if` on register numbers may exceed SceShaccCg's limits, compile slowly or run slowly. One specialised program per game shader (M16) is the way out.
3. **Program cache round trip.** All three native programs cold-compile and store in Console Size mode on the 512 KiB launcher stack. Subsequent runs report three hits and render the logos, title and garage, including the protected comparison's inspected images. This establishes the tested O1 profile and verified archive; O3 and other archive builds remain separate checks.
4. **Native resolution (M16).** The frame is shown at 640x480, scaled 4:3. Rendering at 960x544 needs xd3d8 and rhi to scale viewports and targets (M15-D6 defers this to M16).
5. **Pacing.** M15 retains the kernel's 59.94 Hz source and disables vitaGL's additional vblank wait through `vglWaitVblankStart(GL_FALSE)`. The verified archive's setter normalizes its argument to zero/one and stores it at its data anchor +0x4D4 (`vgl.o`, offset 0xC98); the installed `vgl.c` identifies this as `vsync_interval`. `gxm.c` tests it before waiting in the display callback and system-app scene end. GPU completion/display-queue synchronization remain intact. On the desktop the two waits gave 40 fps at the title, so that context already uses interval zero. The production Vita package renders all 3,597 opening-route frames and exits 0 with this setting. The actual-context SDK shim rejects the previous enabled wait and passes an explicit disable call. Low-speed measured rendering is M16 work; see the performance note for unpaced timing limits.
6. **The uniform count.** The combiner program declares 62 vec4 uniforms (`combiner_fragment_vectors()`, counted from its sources). A desktop driver that reports fewer fails at startup with a message saying so. vitaGL's reported 16 is meaningless (§2); actual device compilation accepts this program. That observation does not establish a universal SGX uniform limit.
7. **The RAM threshold on a device.** The native launcher leaves 8 MiB still-free user RAM outside vitaGL's pools after the 161 MiB guest block and pre-main 64 MiB newlib heap; the smoke app keeps 16 MiB. Console Size allocation and the protected opening route fit. PC measurements, live allocation failures and bounded-handoff validation are recorded in `2026-10-09-m15-memory.md`; this does not establish memory fit for every level.
8. **SGX performance (M16 work, no change now).**
   - **`discard` in both fragment programs.** Both always contain the alpha test's `discard`, even when the test is off. An Always-alpha variant can omit it. Its effect on this SGX pipeline needs device measurement before a performance claim.
   - **Vertex buffers.** M15 replaces whole-arena uploads on Vita with draw-relative vertex and index buffers, fixing vertex-program layout exhaustion. A smaller buffer ring remains a measured M16 candidate; it needs explicit GPU fence ownership before replacing the driver's existing purge-list lifetime.
   - **Per-draw state.** Each draw sets all GL state, uploads all its uniforms and binds four textures. A state cache would trim that.
9. **Mipmaps on partial chains** are lost (§1). This is M16 work.

## 4. M15 host file descriptors (2026-10-09)

Vita newlib file descriptors are table indices, not kernel `SceUID` handles.
The installed `libc.a` (SHA-256 `98873685f7effd5c5b0fff2abf180417c10c5a90ffa74c6b041e4ace6ba35b39`),
`lib_a-syscalls.o`, `_write_r` at `0x0`, calls `__vita_fd_grab` at `0xC`.
Its file branch loads the kernel handle from the descriptor record at `0x2E`
before calling `sceIoWrite` at `0x34`, then drops the record at `0x3E`.
This was checked with `arm-vita-eabi-objdump -dr`, not on a device.
The host's crash output uses `write(2, ...)` and `write(fileno(log), ...)` so
newlib performs that translation. These calls bypass stdio buffering, but can
still take newlib's descriptor-table locks. Passing `fileno(log)` directly to
`sceIoWrite` would address the wrong handle.

## 5. M15 packaging paths (2026-10-09)

The installed VitaSDK `share/vita.cmake`, `vita_create_vpk`, appends its `FILE`
resources to a flags string without quotes before `separate_arguments` parses
it. A source under `JSRF Decompilation` becomes two arguments to `vita-pack-vpk`.
`cmake/vita_package.cmake` quotes each resource pair and preserves the macro's
`resources` dependency list in the wrapper's scope. A small VPK with a build
folder containing spaces was packed and its archive contents checked. No SDK
files were changed.

The wrapper initializes the SDK's persistent `VITA_PACK_VPK_FLAGS` cache before
appending each target's resources. Otherwise a fresh configuration stores the
first target's resource list as defaults for the next target. The SDK-backed
regression project at `tests/cmake/vita_package/` configures two packages in a
fresh spaced directory, rejects leaked cached flags and checks both archives:
configure with `-DVITASDK=/usr/local/vitasdk`, build, then run `ctest` there.
## Device initialization finding (2026-10-09)

TMServer launched the smoke SELF on the connected devkit from its full host
path; raw `ux0:` launch returned ENOENT although TMServer could list the files.
The first smoke log reached `input: gamepads on`, then incorrectly reported
`vglInitExtended failed`. The installed driver returns a **resolution-fallback
flag**, not success. Its ordinary 960x544 initialization returns `GL_FALSE`.
The linked smoke ELF disassembly confirms this: `vglInitWithCustomSizes.part.0`
at `0x81034C10` sets the stack flag at `+0x5C` to zero at `0x81035676` when the
requested size fits, then returns that flag at `0x81035644`; initialization
and setting `vgl_inited` precede the return. The local driver source agrees.

The frontend must continue after this return. The desktop regression under
`tests/cmake/vita_context` compiles the actual Vita frontend against a narrow
SDK shim and reproduces rejection of a normal return before the fix. It also
checks the requested dimensions, memory threshold, display wait and signed
threshold guard. This does not simulate shader compilation or device memory.

The erroneous early exit also produced a syscall critical-usage report in
newlib's `_free_vita_heap` (linked symbol `0x811AFF6D`, relocated on device),
with `sceKernelFreeMemBlock` reporting `0x80024703`. That report is recorded
separately; fixing the return interpretation did not fix it. Later runs and
the process-exit correction are recorded below.

## 5. Device compiler, presentation and exit findings (2026-10-09)

The complete O1 smoke compile overran the default 256 KiB launcher stack:
the completed core has SP and DFAR below its stack base inside SceShaccCg.
A 1 MiB smoke stack rendered the scene, with peak use of 311,472 bytes.
`vita_compiler.h` selects SHARK_OPT_SAFE (installed `vitashark.h`: O1), with
the other installed defaults unchanged. The archive digest and a profile
derived from those actual constants enter the program-cache driver identity.
Three cached programs render on subsequent launches. The native host also
cold-compiles all three programs on its 512 KiB stack in Console Size mode
(device validation note). O3 with sufficient stack remains untested; the
earlier O3 assertion does not establish that O3 itself caused the failure.

The oversized present triangle drew into the right pillarbox on the devkit.
Installed `misc.o`'s `glViewport` only updates the GXM viewport transform;
its path calls `sceGxmSetViewport`, not a viewport clip rectangle. The
matching local source `source/misc.c` agrees. Two triangles bounded by the
clip-space square produce black outer columns on the device. This changes
only present geometry; its texture-coordinate rule is unchanged.

Warm smoke shutdown through newlib `_free_vita_heap` reports
`sceKernelFreeMemBlock` error `0x80024703`, **BLOCK_IN_USE**, not an invalid
handle. vitaGL leaves GXM alive until process exit, and freeing a still mapped
heap is the inferred cause. After smoke cleans up its own objects, it now
uses `sceKernelExitProcess`, as the native host does. The final console shows
normal process unload without the free-memory syscall report.

The same run revealed `sceKernelDelayThreadCB(0)` with error `0x80020005`,
**INVALID_ARGUMENT**. SDL's Vita `SDL_SYS_DelayNS` truncates ns/1000, while
`SDL_DelayPrecise` can issue a positive sub-microsecond final sleep. The Vita
platform sleep now rounds positive remainders up to microseconds, corrects
oversleep against a saturating deadline and uses a positive minimum yield.
The actual implementation is checked against an SDK shim in
`tests/cmake/vita_sleep`; the final device run no longer reports zero delays.

See `2026-10-09-m15-device-validation.md` for observed controls and limits.

## 6. Generated shader compilation (M16, 2026-10-10)

The installed driver accepts `vglSetSemanticBindingMode`, declared in
`vitaGL.h`. Its `glsl_utils.o` implementation stores the supplied enum in
`glsl_sema_mode`. `VGL_MODE_SHADER_PAIR` compiles a vertex followed by its
fragment immediately; `VGL_MODE_POSTPONED` is the default. The matching local
source `source/utils/glsl_utils.c` establishes the paired semantic handling.
M16 scopes immediate pairing around source compilation and restores postponed
mode afterwards, including failure paths. This lets compile status reject a
bad shader before the installed deferred linker dereferences a null program.

The synthetic probe confirmed that comma-separated varying names become
invalid semantic macros. Each varying must have its own declaration. A
separate mux check also exposed sensitivity at exactly 0.5 with oversized
synthetic geometry; two bounded triangles pass the unchanged thresholds.
All six final generated-fragment cases pass on the devkit (1,960 assertions,
zero skips). See `2026-10-10-m16-profile.md` for the immutable identities and
the distinction from production performance/image checks.
