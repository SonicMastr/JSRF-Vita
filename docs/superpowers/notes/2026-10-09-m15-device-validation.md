# M15 device validation procedure

The native and smoke VPKs build and their package contents are checked. TMServer
has rendered the smoke scene on the connected devkit with cold-compiled and
cached programs. Remote buttons, triggers, stick movement, all four touch regions
and timed exit were observed. The audio device opens; audible output remains unverified.
Native CPU isolation and the full 3,597-frame null hash comparison have passed.
All three native shaders cold-compile in Console Size mode. The corrected
default-override GLES2 route then exits 0 with warm programs, matches every
3,597-frame PC reference line and renders the privately inspected protected
probes through the garage. The latest bounded-storage and driver-pacing
configuration is checked separately; its production timing run has completed
all 3,597 frames, rendered opening gameplay and exited 0. The rebuilt
first-error-propagation package's fresh null parity check also completes and
exactly matches all 3,597 reference lines. See the final comparison
below and `2026-10-10-m15-performance.md` for the measured speed and limits.
The local staging folder and its game translation, save
snapshot and hash references remain outside the repository (AGENTS rule 3).

Install the smoke (`JSRF00001`) and native (`JSRF00002`) VPKs with VitaShell.
On the devkit, the installed `psp2run` also launches an extracted package's
`eboot.bin` by its full host path with `/device:host0 /console:all /ttyFormat:text`.
This avoids installation and preserves the existing TMServer file-serving root.
Supply the extracted NTSC-U game at `ux0:data/jsrf/game/`, including
`default.xbe`. The runtime compiler `libshacccg.suprx` comes from the user's own
Vita; README gives vitaGL's required locations. Check the smoke quad, tone and
controls first, and retain `smoke.log`.

For the deterministic comparison, copy the existing PC warm snapshot's contents
to a separate `ux0:data/jsrf/verify-userdata/`, and copy the committed
`tests/integration/inputs/new_game.txt` to `ux0:data/jsrf/new_game.txt`. Use this
`ux0:data/jsrf/jsrf.cfg`:

```text
--renderer gles2
--mute
--deterministic
--unpaced
--run-for 60
--replacements none
--userdata ux0:data/jsrf/verify-userdata
--input-script ux0:data/jsrf/new_game.txt
--hash-log ux0:data/jsrf/vita-hashes.txt
--log ux0:data/jsrf/verify.log
```

The PC reference has 3,597 frames from this route and the same initial warm
snapshot with no overrides. The first device run writes its hashes without
`--hash-compare`, so a newlib math mismatch does not stop the route early.
Compare the returned log against that reference on the PC or rerun with
`--hash-compare` pointing to its copy. Never compare a default-overrides run
against this no-overrides reference: the heap's stale bytes differ. Repeat the
default-overrides comparison with its matching PC reference and fresh warm
snapshot after the no-overrides route is understood.

Before the second cache run, restore the original warm snapshot and preserve
the first log. The smoke app shares these programs and can populate the cache,
so remove the owned shader cache first when a cold compile is intended.
Three successful cache stores should become three cache hits;
images and hashes must agree. Cache rejection/import failure compiles source.
Keep the cache failure lines if any entry does not reload. Files under
`ux0:data/jsrf/shaders/` are owned shader cache entries and can be removed to
force a cold compile.

For the interactive audio/control and speed check, replace the entire config
with just `--renderer gles2`. This removes the verification userdata and log
overrides as well as the deterministic, script, mute, run-for, replacements
and hash options. Defaults use regular saves at `ux0:data/jsrf/userdata/` and
`jsrf.log`. Check the logos,
title and garage, sound, both sticks, triggers and touch mappings. Retain frame
timing lines at the title and garage; the unpaced verification run measures
correctness and does not establish real-time speed. Start+Select for two host
seconds exits both modes.

Inspect CPU TLS isolation, free-memory phases, arena budget, successful-exit
portable x87 counts and the last complete line on failure. Device findings must
settle memory fit, cache rendering, newlib math and one pacing rule before M15
is complete. Vita3K may test functional paths if the user permits its download;
it cannot supply hardware Cortex-A9 timing for M16.

## Observed smoke runs (2026-10-09)

The O1 combiner compile overflowed the default 256 KiB launcher stack. Its
completed core records SP `0x81240EA8` and DFAR `0x81240EA0`, below stack base
`0x81241000`, with a data abort inside SceShaccCg. With a 1 MiB launcher stack,
the scene rendered; a later mini core reports peak main-stack use `0x4C0B0`
(311,472 bytes). Cold startup took roughly seven minutes; warm startup loaded
all three programs without compiling the source. This is not an O1/O3 speed
comparison: O3 with sufficient stack has not been tested.

Screenshots exposed the oversized present triangle extending into the right
pillarbox. With two triangles bounded by the clip-space square, all 126,208
pixels in the sampled outer columns (0–115 and 844–959) are black, versus
57,790 nonblack pixels before the fix. Images remain outside the repository.

Remote Cross produced pad bit 256; L/R together produced 49152, with visual
trigger indicators and left-stick movement. Start+Select produced 48, stayed
alive after a shorter hold and exited after two seconds. The final smoke log
ends with `smoke: done`. Returning through newlib originally reported
`SCE_KERNEL_ERROR_BLOCK_IN_USE` while freeing its heap after vitaGL startup;
the smoke now cleans its own objects and exits through `sceKernelExitProcess`.
SDL's precise sleep also attempted a zero-microsecond Vita delay and produced
`SCE_KERNEL_ERROR_INVALID_ARGUMENT`. The platform sleep now rounds positive
delays up to microseconds and corrects oversleep against its deadline. The
final warm run rendered and exited without either syscall report. TMServer's
mapped drive cached an open log's contents; fetch live logs with `psp2ctrl cp`.

## Native startup findings (2026-10-09)

The installed newlib `_start` prepends a synthetic program-name argv entry;
TMServer supplies its `host0:.../eboot.bin` path as the first load argument.
The original parser refused that second program name. The Vita entry now
recognizes only this leading host SELF path; ordinary unknown positional
arguments still fail. The actual parser regression failed before the fix,
then the 12 option-file cases passed with 74 assertions.

The next boot's CPU-isolation check failed before guest allocation. In the
linked ELF, libgcc `__emutls_get_address` takes its single-thread branch because
`__gthread_active_p` returns zero; pthread key functions are unresolved weak
symbols. SDL's threads are real kernel threads, so this branch shares CPU
state incorrectly. Explicit whole-archive linkage of the installed
`libpthread.a` supplies strong key/once/mutex functions; ordinary `-lpthread`
does not extract archive members for weak references. Device retest passed:
the native host allocates its 161 MiB guest block, calls the XBE entry, and
completes one virtual second through the null renderer with exit code 0.
That run reaches 8,942 translated entries, 154 replaced XDK entries and 97
implemented kernel imports. Arena peak reservation is 66,064,384 bytes,
peak commitment 62,230,528 bytes, highest end `0x06481000`. The devkit's large
free-memory allowance does not establish retail memory fit.

A standalone device probe found `std::filesystem::relative` returns empty
with ENOTSUP, despite the cache marker existing; lexical relative paths fix
the warm-cache classification. Canonicalization also returned empty for
distinct hash paths and incorrectly rejected `--hash-compare`; normalized
device-path comparisons now allow it. Newlib does not support `%zu` and
does not consume its argument, corrupting later diagnostics. Portable size
logs use `%llu` with explicit wide unsigned casts instead.

The corrected comparison stops at frame 1 in all three hash regions.
Matching frame dumps locate the first word difference at `0x0022E5D4`:
PC `0x3F7FFC0C`, Vita `0x3F800000`. Read-only Ghidra analysis ties its writer
to `0x001BAF70`'s RSQRTSS/RCPSS camera path. The scalar estimates computed
exact values while the PC used AMD SSE approximations. Spec M15-D12 adds
verified reference-CPU tables; the initial scalar regression failed at
input 1 before the fix and now returns the PC bits. Capture verification
and a million mixed-lane scalar/packed comparisons pass on the PC.
The device then matched all 60 frames of a one-second run, and all 2,160
completed frames of the full route. At the first title Begin/End draw it
throws an unhandled `std::bad_alloc`, before the next hash record. The fault
PC resolves, after SELF relocation, to newlib `_kill_r`'s undefined-instruction
abort path. Allocation-failure diagnostics are being added before changing
the 64 MiB heap budget; full parity remains pending. The first unpaced null
timing samples are 4.81 fps at frame 601 and 5.26 fps at frame 1201; these
are CPU-route measurements, not native GPU or real-time pacing results.

The strongest whole-branch reviewer found one further startup-error exit
path in native main. It now flushes the log and calls the process exit API
on every returned boot status. An actual-entry shim regression fails before
the fix and passes for returned statuses 0/1/2 and parse refusal afterward.

The extracted game transfer completed with 3,220 reported media-file successes
and no transfer errors. All 3,221 files, including the XBE, have matching
source/device sizes (2,498,145,117 total source bytes). This checks lengths,
not a full media-content hash. The private warm snapshot and input script
were transferred separately, including the 2,560-byte partition-0 image.

The allocation-handler rerun identified frame-arena vector growth; explicit
1.5x growth passed the previous title allocation failure with the unchanged
64 MiB heap. It then stopped normally with comparison exit code 3 at frame
2,161, tick 2,302: game globals and the game object still match the PC, but
the heap differs. Windows and Linux dumps at this frame match each other;
the Vita dump identified two flushed denormals and 36 invalid-result NaN
signs. The per-thread floating-point setup and SSE result fix restore a
byte-identical frame-2,161 dump. The run matches 2,553 frames, then reports a
later heap mismatch at frame 2,554. A fresh snapshot run is dumping that
frame; detailed evidence is in `2026-10-10-m15-floating-point.md`.

TMServer touch playback tested front points `(100,950)` and `(1800,950)`
within active bounds `(0,0)..(1919,1087)`, then rear points `(100,400)` and
`(1800,400)` within `(0,108)..(1919,889)`. Smoke logged masks 64 and 128 for
the stick clicks, then 8,192 and 4,096 for White and Black. Every one-second
contact returned to zero, and Start+Select ended the process with exit code 0.
The local COM round-trip check validates all six report headers, including
unused slots, before playback. No touch events were sent during hash runs.

Native GLES2 with default overrides loads all three cached programs and opens
the 48 kHz stereo system audio device. The frame-600 probe renders the
Smilebit logo, and a TMServer application screenshot shows the loading screen
centred in the 960x544 output with black side bars. These images stay in the
private Temp artifact folder. The frame-1800 probe also completes. This run
has a requested heap dump, which enables per-frame hashing even without a
hash-log option; its timings include that work and probe readback/I/O.

At the first title Begin/End draw, the native GLES2 process stops. The last
backtrace caller is `gpu_alloc_compressed_texture` at linked ELF
`0x81AE9C14`, immediately after its call to `vgl_realloc`. The measured
process relocation is `0x3D000`, from module start `0x8103EFB1` versus ELF
entry `0x81001FB1`. The installed function routes GPU-pool pointers through
`sceClibMspaceRealloc`. That establishes the allocator path, not the cause
of its failure. TMServer refuses a manual dump of the application-suspended
process; its console, log, module metadata and private original ELF were
retained, then the owned stopped process was killed. A link-only diagnostic
package records compressed-upload dimensions and mip levels; its build flags
and normal SDK package were restored afterward. Full title/garage rendering,
audible output and retail-sized memory fit remain pending.

The subsequent `native-x87-fixed` null-renderer run completes all 3,597
frames and exits 0. Its device hash file matches every frame/tick and region
hash in the PC no-overrides reference; the frame-2,554 dump and map are
byte-identical. The SSE and x87 arithmetic corrections are documented in
`2026-10-10-m15-floating-point.md`. The GLES upload diagnostic now runs
without dumps or hashes, avoiding the earlier implicit lockstep hash cost.

With probes still enabled the upload diagnostic hits the unchanged token
watchdog, so the next run omits probes as well. That run reaches the title
and exits through the allocation handler during the next CPU frame's
reservation; it does not reproduce the earlier compressed-reallocation
crash. The memory note records this separate limit and its regression.
A standalone device probe returns from its BC1/BC2 POT and NPOT mip uploads,
but small levels report SceGxmDbg transfer-width errors despite `glGetError`
returning zero. Successful GL returns therefore do not establish correct
small-mip uploads, nor exclude an in-flight texture-allocation problem.

The texture-snapshot and bounded frame-reuse changes pass the prior host
allocation failures. `native-gles-frame-reuse` records 307 returned compressed
uploads, then stops at `game::math::lerp`'s first `VLDR s14,[r1]`, linked
ELF `0x81CEEB60`, runtime `0x81D29B60`. Module entry `0x8103CFB1` establishes
relocation `0x3B000`. There is no allocation-handler report on this run.
Driver diagnostics also name transfer source addresses not aligned to 16.
Neither the pointer value nor the relationship between these failures is
known yet. TMServer refuses register reads/suspension of the application-
suspended process even after attachment; its private console/ELF/modules and
upload logs were preserved and only that owned process was killed. The next
run launches in `psp2run /debug` mode to capture the exception registers.

The debug run `native-gles-reuse-debug2` reproduces that instruction at
runtime `0x81D2AB60`. Its exception registers show `r1=r2=0x8D9D6C2A`,
guest base `0x86400000`, `DFAR=0x8D9D6C2A`, and `DFSR=1` (alignment fault).
The guest input is therefore `0x075D6C2A`, only two-byte aligned. Ghidra's
original `0x0014C8B0` uses `MOVSS` for every vector load and store and permits
this address. The native adapter supplies the correct converted pointer;
the C++ override's typed component access instead emitted `VLDR`.

`lerp` now copies both inputs into aligned local vectors before arithmetic
and copies the result back. Regression coverage checks offsets 1, 2 and 3,
an overlapping output, identical inputs and untouched neighboring bytes.
A GCC alignment-sanitized standalone call fails on the old implementation
and passes all offsets after the fix; both Windows presets pass the math
tests. Vita object disassembly confirms integer `LDR`/`STR` at guest edges
and VFP loads/stores only on the aligned stack. `native-packed-lerp` passes
the former fault and renders through frame 2,222, then exits 1 through the
allocation handler at the following frame reservation: 44,626,176 live
heap bytes, 15,998,720 free, 60,624,896 obtained within the 64 MiB budget.
This is a later memory limit, independent of the corrected alignment abort.
The next diagnostic records reservations and frame-pool acquisition/recycle
to identify whether available large arenas are being missed.

### Full route under Console Size (2026-10-10)

The completed `native-console-memory` run uses TMServer's Console Size
setting, confirmed by the reduction to 175,112,192 free user bytes before
guest allocation. It completes all 3,597 game frames and exits 0 after the
combined frame-arena, packed-vector, pool-alignment, stable vertex-layout
and compressed mip-tail corrections. The console reports no GXM transfer
or USSE allocation errors. A private devkit screenshot shows the garage,
characters, ground/building textures and dialogue, with black outer columns;
no screenshot is committed (AGENTS rule 3).

Eighty random PC observations per thread were captured in the garage.
Debugger suspensions total 1,074.904 ms over 20,631.006 ms wall time, so
these observations are excluded from uninstrumented timing claims. Of 160
vertex-worker observations, 32 resolve to `xshader::run_batch`, nine to
`read_source` and twelve to `VertexWorkers::wait_for_job`. Of 400 observations
across five Xbox host threads, sixteen resolve to `run_batch`, four to
`read_source` and seven to `native::run_game_row`. Most remaining observations
are in kernel/other-module addresses, including sleeping threads. These are
PC frequencies, not exclusive function costs; `ClockRun` units and zero
reported stack-use fields have not been independently verified. The actual
module entry relocation and matching immutable ELF were used to resolve PCs.
This identifies vertex interpretation/source gathering as M16 candidates,
without claiming a measured percentage of rendering cost.

The console-sized cold-shader run initially stops before compilation because
its PC reference file was not staged. After staging it, the restarted run
compiles and stores all three programs on the native 512 KiB launcher stack:
the stage program from 8,142 to 10,859 ms, the combiner from 10,874 to
300,546 ms and present from 300,559 to 300,995 ms. It then enters the XBE
and matches the first 2,160 frames. Frame 2,161 (tick 2,302) differs in the
guest heap against the default-override PC reference; this is being isolated
with matching PC/device dumps. It is distinct from the completed no-override
full comparison. The inspected frame-600 probe shows the Smilebit logo;
frame 1,800 shows the warning screen. Full default-override hash parity and
inspection of the protected probe images remain pending. These hash/readback
timings are not performance baselines.
The original devkit memory setting must be restored after console-sized
tests finish.

### Live title playback and a separate upload failure

The private `native-live-drain` run reaches the animated JSRF title in Console
Size mode with default overrides, live input and the audio device enabled.
Its audio observer forwards arguments/results unchanged and records 5,376
successful output calls, 217 nonzero buffers, peak sample 14,696 and no output
failures. This establishes nonzero buffers accepted by the hardware API;
physical audibility remains unverified. The observer and texture waits affect
timing, so its render durations are not an uninstrumented baseline.

That run eventually fails a frame-arena reservation and then the watchdog.
It does not establish complete live gameplay. The original live build and
a fresh build with the scalar-normalizer correction both reproduce a kernel
mspace reallocation abort reached from `gpu_alloc_compressed_texture` during
title loading. The latter's measured native relocation is `0x5C000`, and its
backtrace `0x81BCFE55` resolves to linked `0x81B73E55` after `vgl_realloc`.
The synchronization experiment drains GXM 2D transfers before and after each
compressed upload and passes this loading point. Async writes into reallocated
storage are a source-supported explanation, not a proven origin for every
corrupt metadata byte. The separate rapid-mip probe completes without a fault
and does not reproduce native drawing's lifetime pattern.


### Corrected default-override protected comparison

`native-segment-gles-parity` completes under Console Size and exits 0. The
fetched hash log exactly matches every frame/tick and all three regions of
the 3,597-line PC reference; its 25 later frames are outside that reference.
The fetched frame-2,161 globals (600,340 bytes), object (34,880 bytes), heap
(16,551,936 bytes) and region map are byte-identical to the PC dump.
Protected images at 600, 1,800, 2,161, 2,554, 3,000 and 3,590 were fetched
and inspected privately: Smilebit logo, anti-graffiti warning, dark scene
transitions, Corn's garage dialogue and the playable garage scene. The
final draw summary reports 80,544 executed and zero skipped. These hash and
readback timings are excluded from performance baselines. The immutable
test package uses the production successful compressed-transfer ordering;
its earlier fatal error branch does not verify the subsequently corrected
sticky-error path. That path is covered by the actual-wrapper shim tests.

The Windows five-boot pacing diagnostic passes at the unchanged threshold.
Its scoped observer records no file operation lasting at least 40 ms, so
it does not reproduce or explain the earlier 51.23 FPS window. Normal
CMake configuration and binaries were restored and rebuilt successfully
in a fresh developer-shell process after the observer run.

The installed TMServer command list and interop assembly expose controller
recording, screenshots, performance capture and audio-owner metadata, but
no direct audio-sample capture API was found. Hardware acceptance of nonzero
title samples remains established; physical audibility remains unknown.


### Final package parity, checks and device restoration

The immutable `gles-bounded-first-error.vpk` SHA-256 is
`e15ea1096832d02351acff87d9540b067dff9381e397ad98d87851615e40e643`;
its matching ELF is
`2dedcfe6f27d637850cccc24573cac4c375e149151af37a5e6ffd691859f1f59`.
This package contains the production bounded queue, disabled extra driver
display wait and composed first-error propagation fix. The separate
`native-bounded-first-error-parity` run uses Console Size, fresh warm userdata,
default 315 overrides, deterministic unpaced `new_game.txt`, 60 virtual
seconds, null rendering and mute. No probes, dumps or WAV output are enabled.
It exits normally by `run-for elapsed` at 1,216,434 ms, with 3,597 frames.
Freshly fetched device hash lines exactly match all 3,597 PC frame/tick and
game-global/object/heap reference lines; no extra frames are present.

These are distinct evidence sets: prior protected GLES2 hash/dump parity,
production GLES2 completion with dialogue/freeplay images and observer-free
timing windows, and latest-package null guest-state parity. The null run
does not establish GPU correctness or speed. The latest error fix leaves
the successful GPU copy/wait order unchanged; actual composed-wrapper
tests exercise its rare failure paths without inducing a hardware fault.

Final warning-free validation: x86 full suite with the actual XBE 18/18
(3,300.86 seconds), x64 full suite 7/7 (89.05 seconds), GCC and Clang
1,241 unit cases each, available portable GCC/Clang/FMA/ARMv7 checks, and
the Vita package. AArch64 is unavailable and skipped. SDK composed-wrapper
tests pass 8/8 on MSVC and GCC; the actual-context regression verifies the
single explicit driver-vblank disable call. Original desktop pacing
thresholds and the ten-second token watchdog remain unchanged. The final
strongest-model whole-branch source review closes all material findings
after one fix round; the reviewer did not rerun these checks.

After fetching the final files, TMServer's process snapshot contained only
the firmware shell. The original saved memory-size setting, DevKit Size
(`bootparam:/memory_size_switch = 1`), was restored and the device rebooted.
After reconnection the setting again reads 1. The original TMServer
file-serving root was retained. Earlier pending statements in this note
describe the chronology before these completed checks.

Coverage remains the opening route on this devkit, not every level or a
separate retail Vita. Remote input drives the native menus/dialogue and
quit chord; the smoke verifies the full pad/touch mapping. Nonzero music
buffers reach the device audio API; physical audibility remains unknown.
Performance remains far below real time and is M16 work.
