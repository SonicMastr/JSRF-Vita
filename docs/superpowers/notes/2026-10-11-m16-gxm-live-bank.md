# Actual game vertex bindings on GXM

Private observer runs capture immutable raw vertex/index bytes, complete NV2A
microcode, declared inputs, original constant bits, target dimensions and UV
scales from the measured title/early-garage route. Each observer retains all
2,999 guest records and matches the longer Windows-native reference exactly.
These captures contain game data and remain outside the repository. The
temporary host hook is removed from the normal Windows build after capture.

## The measured shader-storage failure

The first actual-device replay uses the unchanged 64 KiB vertex-USSE pool.
Its first seven admitted program/layout bindings match all sampled CPU-reference
pixels, but the eighth fails patching with `0x805B0023`. The graphics error table
and installed shader-patcher header identify this as
`SCE_GXM_ERROR_OUT_OF_VERTEX_USSE_MEMORY`. Allocated vertex USSE is 62,984 bytes
at failure. A program-count model alone did not prove code-storage capacity.

Increase vertex USSE to 128 KiB, retaining ordinary uncached-main mapping,
shared GXP registrations, pair limits, draining and unmap/free order. The same
11-binding replay then passes both geometry pools: 14,021 sampled pixels,
max 0/255 error, no numeric/bank/budget fallbacks, 11 retained pairs and sources,
105,632 vertex / 86,776 fragment USSE bytes. All three memory totals restore
exactly. Nine bindings produce non-clear reference pixels; two are off-screen
in these selected draws and establish patching/admission only.

## Live corpus scope

A second corpus captures the first binding of each of the 18 measured raw
programs, including bindings rejected by the existing numeric-domain checks.
Together with the 11 admitted bindings it has 29 cases. Normal and Razor device replay
passes on both pools: 41,674 sampled pixels, 25 visible cases and 5,383 non-clear
reference pixels per pool, max 0/255 error. Admission is 17 GPU draws and 12
owned CPU fallbacks, with 11 shared program pairs/sources. Rejected bindings
retain their original bits and use the CPU path; no admission threshold or
comparison tolerance is relaxed.

References execute the captured programs on the CPU and render the resulting
owned vertices through the same GXM color/raster path. Device GPU comparisons
use the actual raw bytes and original constants. A fixed screen grid plus
CPU-reference triangle centroids samples small visible geometry. The test
counts non-clear pixels explicitly, avoiding an all-empty parity claim.
This isolates vertex transforms and diffuse output: fragment materials,
sampled UVs, depth interactions and whole game frames require separate checks.
It is sampled pixel parity, not full-framebuffer equality. Some programs have
no visible selected draw; their visible output remains unqualified.

## Regression and memory checks

Normal and Razor complete suites each retain 1,588 frames / 1,654 scenes per
geometry pool, with unchanged pixel tolerances and texture traffic counters.
Separate synthetic native probes retain 145 parity cases and 24 point cases per
pool at max 0/255, plus shared fixed/native pressure and recovery. Final SDK,
host capture and probe builds are warning-free. The normal Windows build has
its public census source restored and no private top-level CMake include.

Stronger normal/Razor startup probes hold an actual eight-MiB ordinary-main
block while retaining all 11 admitted live programs and 230 textures
(21,186,560 bytes) simultaneously. The 64 MiB heap, 161 MiB guest block and
512 KiB main stack remain unchanged. The model now includes the first private
native-GXM host's 15,073,280-byte footprint, summing each VELF PT_LOAD memory
size rounded to 64 KiB. This is a conservative model assumption, not an
observed loader granularity. Normal/Razor probe footprints are 1,114,112 /
1,179,648 bytes, with corresponding 13,959,168 / 13,893,632-byte shadows.
Both pools pass texture pressure/reuse and drain to exact original memory
totals. This checks simultaneous code, shader and image reservations; the
actual game's dynamic memory high-water mark still needs qualification.

## Actual native-host integration

A private native-host integration uses this GXM backend, the exact live 18/2
banks and a 24 MiB / 256-image texture budget. Generated game code retains the
private size candidate; public compiler defaults and renderer options remain
unchanged. Its five-virtual-second actual-Vita opening run exits successfully,
renders 301 frames, and all 302 guest records exactly match the longer Windows
reference. It retains 218 images / 18,067,040 image bytes, with 131,072 uploaded
bytes and no copy-on-write images or pool fragment waits. The opening segment
has 756 generic fragment draws and no programmable or fixed GPU-vertex draws.
Therefore this is whole-host startup/texture/guest-state evidence, not a
real-game GPU vertex qualification or a performance improvement.

The banks contain all 18 raw vertex programs and two measured combiner keys.
Only the admitted 11 programs are patched in this corpus. Presence of the
remaining binaries is not GPU execution evidence, and this color-only replay
does not qualify the two live fragment links. The longer actual-host vertex/
material route, audio, broader routes/platforms and remaining NV2A domains
stay open.
