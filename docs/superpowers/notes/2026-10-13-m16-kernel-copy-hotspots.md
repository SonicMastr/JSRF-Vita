# M16: kernel copy hotspots and exact-byte copy trials

CPU102 resolves the formerly unnamed SceLibKernel work in actual JSRF on the
devkit. The largest range is `sceClibMemcpy`, at 13.14% of PC samples.
Two private replacement experiments fail the unchanged general performance
gate. Their results support measuring callers and avoiding copies before
replacing the shared copy routine. The public runtime is unchanged.

## Actual JSRF capture

CPU102 uses the same SELF and ELF as CPU98: the qualified private four-vertex
scanner, scratch-memory vitaGL/GLES2, detailed scopes, renderer on core1,
admission workers on cores0/2 at priority 160, and the unpinned producer.
There is no runtime copy replacement in this build.

The clean native capture contains 521,326 PC samples, 1,380 resolved functions
and 120,058 samples attributed only to modules. Its actual capture interval
is 745.2 ms at 333 MHz. Frame 2401 reports 5.96 FPS; this remains an exploratory
window without protected scene identity or sustained performance qualification.
Run-for completes, the owned application is absent, and configuration readback
matches exactly. The Razor breakpoint monitor exit is recovered from these
completion checks; a guest exit code was not observed.

An exact-path TMServer reader binds the kernel module to the same PID as the
capture. It records fingerprint 23,731,055, executable segment base 0xe000dbd0,
size 59,608, an unwind table and 388 export rows. The local VitaSDK firmware 3.60
NID database names exports; their Thumb addresses, matching unwind entries,
next unwind starts and raw owned instructions establish the hot ranges:

| Routine | Code range, end excluded | Samples | Share of PC samples |
|---|---|---:|---:|
| sceClibMemcpy, NID 0x14e9dbd7 | 0xe000dbd0–0xe000dc50 | 68,491 | 13.13784% |
| sceClibMemset, NID 0x632980d7 | 0xe000dce0–0xe000dd40 | 10,935 | 2.09754% |

The single hottest PC, 0xe000dbfa, is the memcpy bulk loop's `ldm.w`.
The loop combines integer loads/stores, VFP transfers and source prefetch.
The linked JSRF ELF's `memcpy` branches to `sceClibMemcpy`; vitaGL's `NO_CLIB`
flag alone therefore would not select a different routine in this toolchain.
PC counts do not establish callers, copied byte counts or memory types.

CPU100's reader failed because memory reads require attachment. CPU101 read
text and unwind bytes with attachment, then failed because library export
metadata requires suspension. Its corrected manual reader succeeded but the
game exited before the manual Razor retry. These failures and provisional
CPU98 address correlations are retained separately. CPU102 completes the
corrected bounded attach/read/export-suspend/resume/detach sequence before
Razor capture. It changes no device code or data and takes no other app's
connection. The installed TMServer `AttachedProcess` and `SuspendedProcess`
samples provide the lifecycle contract.

## Exact-byte device experiments

Each experiment has its own deliberately faulty RED binary, which omits one
byte and fails content checks. Each GREEN passes 13,395 checks: sizes 0–257,
4095/4096/4097/65536/1048576; every source/destination offset pair from
0/1/3/15; end-of-block tails; unchanged source, destination guards, returned
pointer and FPSCR. Source is cached main RAM; destinations are cached main,
uncached main and CDRAM. Separate blocks exclude overlap semantics.

Timing alternates order for three rounds, at offsets 0/3 and sizes256/4096/
65536/1048576. The probe's owner is pinned only to core1 and restores its
affinity. Corrected builds are warning-free, clock readback is 333 MHz, and
all probe applications exit and leave the device app absent.

| Candidate | Cached main change in time | Uncached main change | CDRAM change |
|---|---:|---:|---:|
| V1, four independent integer vector loads/stores | +138.68% | +69.57% | +0.66% |
| V2, aligned postincrement groups and bounded prefetch | +69.46% | +28.33% | −15.27% |

V1's compiled loop spends additional instructions on per-vector addresses.
V2 uses two 32-byte loads followed by two stores, a destination alignment
prefix and source prefetch 192 bytes ahead only when that line lies within
the remaining owned span. Small copies and tails use the original routine.
Both candidates fail the unchanged 5% gate across the memory types and are
rejected as general replacements. No mixed-memory average hides a regression.

V2's CDRAM copies of at least 4 KiB have a 24.18% aggregate time reduction,
with the weakest tested case improving 5.71%; 256-byte CDRAM copies regress.
This is subset arithmetic, not a tested runtime dispatch or an actual JSRF
gain. A CDRAM-specific path would first require actual destination/type/size
evidence. vitaGL's CPU-oriented allocator prefers RAM and falls back through
other pools before CDRAM; buffer uploads still copy their supplied bytes.
The source code does not establish which fallback actual JSRF took.

## Artifacts and next measurement

All artifacts remain outside the repository under Desktop/jsrf-razor:

- `Kernel-JSRF-Capture.md` links CPU102 raw trace, own SELF/ELF and kernel
  resolution sidecars. Kernel bytes stay private. The sidecar does not insert
  kernel names into Razor's native trace or establish a timed PFT timeline.
- `JSRF-Razor-GLES2-GPU-vertices-v100-20261012` and
  `JSRF-Razor-GLES2-GPU-vertices-v101/v102-20261013` preserve failed attempts
  and the confirmed capture, each with source, identity and payload hashes.
- `JSRF-Razor-neon-copy-v1/v2-red/green-20261013`, each version and variant
  in its own directory, preserves fault checks, per-case timings and gates.

Preferred CPU92/GPU93 and scanner trial CPU98/GPU99 remain available with
their own symbols. No renderer change required another GPU capture here.
CPU102 reuses CPU101's unchanged shader-cache staging, avoiding repeated
transfers between immediate runs. The next measurement is a bounded actual
JSRF copy caller/size census, followed by ownership-safe copy elimination.
Stable 60, image/hash/audio, host/CDRAM memory and full coverage remain open.
