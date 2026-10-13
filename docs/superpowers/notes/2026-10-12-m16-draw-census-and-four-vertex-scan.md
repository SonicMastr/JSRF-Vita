# Actual draw census and four-vertex admission scans

The private actual-game runs keep vitaGL/GLES2, the source-built scratch
archive, unpinned recording producer, renderer on core 1 and exception-safe
proof workers on cores 0/2. Public runtime code remains unchanged. Every
capture retains its own SELF, ELF, source, archive/cache identities and hashes
under Desktop/jsrf-razor. CPU92/GPU93 remain the preferred detailed pair.

## Selected-draw census, CPU94

A read-only observer compares the actual selected shader and draw after CPU
fallback and material selection. It records guest frames 2300-2315, resets at
every non-draw command and requires equal pipeline, viewport, layout, bound
textures/samplers and uniform bits. Lists require matching topology/index
mode, valid primitive multiples and at most 65,536 combined vertices. Native
draws additionally require the same retained shader snapshot. Inactive fixed
uniform fields are compared conservatively; this can underestimate reuse.

Across 16 frames: 9,366 draws, 3,734 native vertex draws, 288 CPU NV2A fallbacks,
672 mergeable list edges and 512 compatible strip edges. Strict list batching
could remove 7.1749% of observed submissions. Strip edges are not mergeable
lists. The largest list group has 16 draws. Texture changes account for 4,352
adjacency breaks, versus 2,983 shader, 645 uniform, 121 pipeline and 16 layout
breaks. Owned geometry averages 5,667,019.875 bytes/frame; this is not measured
CDRAM traffic or proof that copies can be eliminated.

The observer makes no draw/GL changes. Its 15 focused checks pass. CPU94
finishes run-for with application absence and exact configuration readback;
its clean native PC export has 400,178 samples and 1,327 resolved functions.
Additional observation work precludes an FPS improvement claim.

## Original proof corpus and rejected envelopes, CPU95

Eight actual JSRF frames 2300-2307 produce 3,062 original interval-proof queries
from 16 programs in one 20,498,381-byte file. Queries preserve exact input and
constant ranges, full microcode, domain options, FPSCR, decisions and reasons.
2,881 succeed; 181 reject at instructions 26/51/58. The file uses exclusive
creation, synchronized worker writes, a 64 KiB buffer and a 256 MiB file cap.
Serialization/control tests fail 8/10 checks before implementation and pass
10/10 afterward. Recording is private and cannot change admission results.

A Windows replay matches all 3,062 original decisions/reasons. Twelve bounded
cache configurations try 4/8/16 keys, 64/32/8 input groups per key and constant
padding 0/1/10/100%. Zero and unit constants remain exact. Only successful
certificates are reused; numeric/domain guards remain unchanged. The best
configuration still calls the original prover 3,076 times versus 3,062 without
the cache. Reject this design before runtime integration or device timing.
An initial analysis incorrectly keyed FPSCR result flags; correcting the key
to control bits leaves these results unchanged. Both reports are retained.

CPU95 completes with exact configuration readback and application absence.
Its native PC export has 330,204 samples and 1,291 resolved functions. The corpus
contains private game microcode and must never enter the repository. This
observer is not a performance candidate or ARM envelope qualification.

## Profiling density and worker priority controls

CPU96 removes only per-draw renderer markers, retaining frame, prepass,
workers, queue and Razor frame synchronization. Restoring those source
changes reproduces the original renderer body exactly. ScePerf PC share
falls from CPU92's 4.65% to 0.50%, and mean passes wall time falls 100.32 to
76.82 ms. Mean prepass wall time increases 48.38 to 99.48 ms, however, and
frame 2401 reports 5.23 versus 5.79 fps. Lower instrumentation cost does not
establish an overall speed gain. Keep detailed profiling as the default.
CPU96 retains 314,646 clean-native PC samples and 1,281 resolved functions.

CPU97 gives the two finite proof workers priority 159, ahead of producer 160.
The SDK System guide's kernel scheduler section explains why equal-priority
threads never automatically yield; creation/get-info prototypes and
currentPriority are checked against VitaSDK headers. Thread creation and
Razor scheduler records verify priority 159 and cores 0/2; workers still block
on semaphores outside joined jobs. Producer priority/affinity remain unchanged.
Mean prepass wall time falls to 25.81 ms, but frame 2401 reports 4.89 fps. This
does not establish an end-to-end gain, so priority 160 remains the baseline.
CPU97 retains 378,862 clean-native PC samples and 1,332 resolved functions.

Both controls finish run-for, restore configuration exactly and prove owned
application absence. These separate short captures do not establish equal
scene/scheduling identity; inclusive marker wall time includes preemption.

## Four-vertex normal classification

The private scanner loads four FLOATn attributes with the original exact
sizes, combines their integer normal-or-zero masks and reduces validity once
per four vertices. Floating compare/select reductions retain original vertex
order, including first-value signed-zero ties. Exceptional values are rejected
before FP work. Remaining vertices preserve load extents. Group size 128, padding,
numeric limits, point/RCC policy, domain propagation and fallback are unchanged.
It allocates no persistent cache or CDRAM buffer.

At ARM 333 MHz, independent frozen-original comparisons pass 3,768 exact
endpoint/rejection/exception/source checks under FZ0/FZ1: FLOAT1-4, offsets
0/1/3, counts 0/1/2/3/4/5/7/8/9/127/128/129/4096, signed zeros, normal
endpoints and exceptional first/middle/last vertices. Three alternating
4096-vertex timing rounds per layout/FZ mode give:

| Probe | Original us | Candidate us | Unchanged 5% gate |
|---|---:|---:|---|
| Identical-code control | 63,573,511 | 63,573,509 | fails as expected |
| Four-vertex classification | 63,591,034 | 45,953,104 | passes, 27.7365% lower |
| 29 captured bindings, qualified admission plus native fallback | 3,556,668 | 3,360,360 | passes, 5.5194% lower |

The combined replay preserves 116 decisions, reasons, errno, exception flags
and source-byte checks across both FZ modes and RCC policies. Initial build
failures from misleading indentation and an accidentally retained template
body are preserved; corrected builds are warning-free. Native kernels and
domain arithmetic are identical between the combined timing paths.

CPU98 uses exactly the qualified scanner body, with other admission code,
worker priority 160 and detailed profiling unchanged. Its clean native PC
export has 390,644 samples and 1,329 resolved functions. Frame 2401 reports 6.00
versus CPU92's 5.79 fps, an exploratory 3.63% difference. Mean renderer/prepass
wall times 162.20/51.42 ms versus 160.37/48.38 ms do not confirm a frame-time gain.
Run-for completion, application absence and exact configuration readback pass.
The candidate stays private; protected-scene FPS, pixels/hash/audio, host
memory, complete coverage and stable 60 fps remain unqualified.

GPU99 is the separately built matching scanner/priority 160, audio-active
actual JSRF capture. Its 27,240,188-byte SGX loads with zero native data errors
and warnings. Run-for, owned application absence, exact configuration readback
and HUD restoration pass. Its scanner source matches CPU98 exactly. SQL export
is unsupported and retained as a separate diagnostic; GUI replay and pixel
correctness remain unverified. GPU93 remains the preferred baseline capture.

## Retained artifacts

All paths are under Desktop/jsrf-razor:

- JSRF-Razor-GLES2-GPU-vertices-v94/v95/v96/v97/v98/v99-20261012,
  each version in its own directory; observer/control/candidate reports are
  explicitly distinguished. CPU-frame2401/cpu.rzr uses that directory's
  jsrf-symbols.self. No clean full-function PFT timeline is claimed.
- JSRF-Razor-four-vertex-scan-v1-red/green-20261012, separate control and
  candidate probe directories with own binaries, sources and failed/pass gates.
- JSRF-Razor-four-scan-admission-v1-candidate-20261012, complete captured
  admission/native fallback qualification.

The Monster Hunter
[particle batching guide](https://github.com/Grarak/mh3-wii/blob/main/docs/optimizations/rendering/particle-batching.md)
motivates measuring compatible draw share before adding merging machinery.
JSRF's results here do not justify assuming that another game's batching
benefit transfers. The next profiling question is the dominant unresolved
SceLibKernel work; raw module-relative PC offsets are retained without guessed
API names. No additional SDK downloads or numeric/budget changes are involved.
