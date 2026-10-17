# Structural admission and geometry work

Actual JSRF CPU135/GPU136 exercise direct owned-frame geometry on vitaGL/GLES2.
Logical upload copies are avoided, but no game-speed gain is established.
The initial hot-proof Vita candidate failed full-FPSCR equivalence in both
production-like and strict builds. A comparison-order fix awaits device
validation. Native key-search device trials and fused attribute scans remain queued.

## Profiling perturbation control

Actual JSRF CPU133 uses CPU129's renderer, admission/fallback workers, native
nibble decoder and shader cache. It consistently compiles `ProfileScope` out
of every caller while retaining Razor initialization, frame synchronization,
CPU PC sampling, GPU capture hooks and matching symbols. The later native key
row is absent. All 182 translation units with xplat include paths resolve the
private profile header before the public header.

The separate CPU run produced 386,940 PC samples and 1,362 named functions over
667.024 ms at 333 MHz. Binding admission and interval proof together account
for 16.350% of direct PC samples. Frame 2401 logs 5.43 FPS versus CPU129's 5.67.
These unpaired windows do not establish a speedup from removing markers.
Detailed scope events are deliberately absent; named PC samples remain.

The application reached run-for completion, was absent afterward, and its
configuration was restored byte-for-byte. The Razor breakpoint ended the monitor
with -1; application completion was checked separately. Guest exit code was
not observed. The Desktop `jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v133-20261013`
package retains its own source, shader cache, SELF, ELF and 414 verified artifact
hashes. This CPU control is not a GPU, image, audio or production qualification.

SELF SHA-256: `4fc315fa9f2e3b3a0d6bb8807bdb847a19a3a5c6156d759fa9aacf6f51fe79f2`.
ELF SHA-256: `893830a8343a75fa8014510c234c91a370150a01258c5ba9aade5fb3093122b3`.

## Broad declaration certificate rejected

One exact-constant proof over declaration-aware input envelopes, followed by a
fresh bit scan, appears to avoid 39 of 71 original group proofs on the 29-case
corpus. That observation is not a valid performance result. Extended valid
tiny-normal cases produce 768 FP/errno mismatches. A zero-crossing RCC enclosure
can also pass where the original narrow reciprocal rejects: widening is not
monotone under this admission policy.

A conservative integration passes 18,560 host comparisons with zero mismatches,
but has zero fast hits on the original captured draws. It is not queued for
device timing. Neither version changes the active JSRF admission algorithm.
The next bounded proof experiment executes the original proof operations for
an exactly selected program, preserving the original failure/fallback policy.

## Exact hot-proof specialization: host passes, current variants rejected on Vita

Private `P/hot-proof-specialization-v1/REPORT.md`, `evidence.json` and
`selection.json` record 43,520 proof comparisons and 20,463 selector checks
passing in strict GCC, production-like GCC and ASan/UBSan runs, with zero
decision/reason/FP-state/errno/source-byte mismatches. Tests cover both selected
definitions; the recommended first hardware trial is case 21 only with
`JSRF_HOT_PROOF_COUNT=1`. Its microcode SHA-256 is
`8b32e6c98214edf8114bf77a202ec755f0621fa1f9eaa4d7c8c66c89dd114d2c`.

The one-program Cortex-A9 object compiled; its selector configuration has not
had a separate host test round. Selection occurs once on an immutable owned
snapshot; unknown definitions retain generic proof execution. Vertex scans,
live constant fetches and ordered interval arithmetic remain.

The initial production-like Vita candidate failed full-FPSCR equivalence at
interval case 7, mode 3: both accepted (`1/1`), but original/hot FPSCR was
`0x22400018` / `0x82400018`; errno was `7/7` and both reasons were empty.
The original control passed 9,248 selector, 40,832 admission, 7,168 interval and
1,856 combined checks. Its placement gain gate failed as expected:
2,903,768 us original versus 2,908,285 us control (0.156% slower), over a
20,616,674-us timed phase. Device application absence was confirmed.

The strict `-frounding-math` control also passes all the same semantic checks;
the strict candidate fails with the identical NZCV mismatch at interval case 7,
mode 3. The captured failed hot source SHA-256 is
`862aa18e16b8dbed05fd6447a67b765ab3944b48829450de1e6667781c77d1d5`.

The diagnosis is compiler reversal of the upper-rounding comparison operands.
A separate private assembly fix executes the original ordered comparison once,
without an FP-state setter or mask. The agent's final source (SHA-256 prefix
`e2e38bbb`) compiled into strict and production-like complete probes. The fixed
strict original control passes all the same semantic checks. The fixed candidate
also fails interval case 7, mode 3: both accept, but full FPSCR is
`0x62400018` / `0x22400018`, with errno `7/7` and empty reasons. This changes
the Z condition flag. The one bounded fix is rejected; no production timing,
production fixed-probe run or JSRF deployment follows. Full FPSCR checks are
not weakened. These results reject the current implementations, not every
possible form of native proof execution.
JSRF137 was built and frozen with 275 source hashes but **was not run**;
hot proof has no JSRF deployment or established game gain. CPU135/GPU136 remain
the latest actual JSRF captures. The numerical/FP and performance gates remain
unchanged.

## Direct owned-frame geometry: actual CPU135/GPU136 private trial

The pinned vitaGL implementation supports `vglBufferData` pointer views and
attempts to map the newlib heap. Mapping success must be verified from actual
successful SDK calls; a non-null vector pointer is insufficient. The private
mapping inventory rejects unknown/unmapped/write-only regions, overflow,
cross-region spans and an incomplete inventory. Host sanitizer checks and a
strict Cortex-A9 compile pass.

The private candidate retains each submitted FrameList until its real GXM notification
completes. It moves existing owners and retains the three-recording budget;
it does not add an arena or recycle on CPU execute return. Separate scratch
view VBOs do not free interior arena pointers. Failed submissions/unticketed
references require a real context drain or terminal quarantine. Host ownership
tests passed 16 cases/87 assertions; exact driver-excerpt ASan/UBSan tests passed
six cases/46 assertions, including notification wrap and query-pointer deletion.
These host checks do not qualify every device retirement/error/splash path.

CPU135's `qualification.json` records actual JSRF, 422,025 PC samples and 1,361
resolved functions over 713.519 ms. Frame 2401 logs **5.40 FPS versus marker-free
control CPU133's 5.43 FPS**. The short runs are unpaired: no sustained or causal
game-speed gain is established. CPU135 did not retain device copy totals.

GPU136 adds file-backed counters to the same CPU algorithm and changes the GPU
capture trigger to frame 2460. Through the frame-2400 report, `game-final.log`
records **2,392 borrowed frames / 1,155,433,004 borrowed bytes** and **eight copied
frames / zero copied bytes**. The final report is 2,880 borrowed frames /
2,221,465,384 bytes, with the same copied totals. These are logical frame-arena
geometry copies avoided; they do not measure physical DRAM/CDRAM traffic
eliminated. The GPU still fetches those bytes, and CPU fallback uploads remain.

GPU136 reached run-for completion; application absence, exact configuration
readback and HUD restoration are recorded in `completion.json`. Guest exit code
was not observed. The 8,842,512-byte SGX capture loaded with **zero native data
errors and zero warnings**. SQLite and XML GPU exports are unsupported; the
export CLI's exit 1 is not a data-error count. GUI replay and pixels remain
unverified (`GPU/sgx-load-status.json`, `qualification.json`). Frame 2401 logs
5.42 FPS in this separate GPU run, not a paired CPU performance measurement.

The frozen `P/vitagl-jsrf-v136-export/source-identity.json` identifies the actual
owned renderer/driver/loop, three owners and archive SHA-256
`5b941fd58b6947714bfb6fbfa58e4634e9adcdc8728ab4aeb548f268bfb48595`.
An extra **4,096-byte mapped tail** is a trial restriction, not a verified value
of `SCE_GXM_MAX_ATTRIBUTE_OVERFETCH`. SDK overfetch, production memory, complete
behavior and sustained performance remain unqualified. No production/default
adoption or stable-60-FPS claim follows from these runs.

Retained evidence is under Desktop `jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v135-20261013`
and `jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v136-20261013`; each package has its
own source and symbols. GPU136's final package qualification records 813 verified
artifact hashes. Its file-backed totals supplement CPU135's missing
counters; they do not change that CPU qualification's recorded limitation.

CPU129's original-frame upload consumes 19.328 ms of renderer CPU time, but
19.238 ms of admission-worker activity overlaps it. Removing that CPU copy does
not predict a 19 ms reduction in frame wall time. Cached heap fetches can also
cost more GPU time than the previous uncached upload. The observed logical copy
removal has not established a game gain; visual and sustained checks remain.

The user reports the audio build works well. Preserve that working audio path
as the behavioral reference during renderer experiments; this report does not
replace automated or measured audio validation.

## Fused six-attribute scan: hardware gate failed

The private exact 48-byte declaration combines five FLOAT scans into three
qualified scans, then restores original input padding/ranges directly. Every
original span/type/slot/constant guard, packed-byte helper, interval proof,
group size, retry and exception replay remains. Strict Vita original-control
and candidate each pass 101,376 group, 48,256 admission and 1,856 combined
admission/fallback checks with complete FPSCR, errno and source-byte equality.
This includes both FZ modes, all rounding modes and exceptional mutations.

Production-like original-control and candidate each pass 25,344 group,
12,064 admission and 464 combined checks. The identical original control
records 2,908,801 versus 2,904,428 us (0.15%); it fails the unchanged 5% gain
gate as expected. Candidate combined qualified admission plus native fallback
records 2,913,941 versus 2,854,491 us: **2.04%**, also failing that gate.
The candidate timed phase is 20,524,602 us, within its 40-second limit, with
333 MHz/core-1 readback and no clock setter. No JSRF deployment, default
adoption or whole-game gain follows. The candidate is correct on this corpus
but rejected for insufficient local benefit; no thresholds are weakened.

Four Desktop `jsrf-razor/JSRF-Razor-fused-scan-<phase>-<variant>-v1-20261013`
packages retain matching SELF/ELF/maps/source/corpus, console, completion,
qualification and 16 verified artifact hashes each. `Fused-scan-v1-results.json`
summarizes them. Application absence was checked after each run.

## Current structural trial: stream admission into submission

CPU129's three complete frames average 92.227 ms of admission prepass wall
time and 69.628 ms of pass execution. The original upload already overlaps
admission; globally joining every verdict before pass execution leaves these
large phases mostly sequential. A private streaming scheduler prototype lets
workers prepare later draws while the renderer consumes results in original
order, including demand claiming of unstarted work. These scopes motivate
the experiment; they do not predict savings because moving renderer work
also changes how much admission runs on that core and competes with production.

Observer138 is a separate, bounded actual-JSRF diagnostic: selected draws in
frames 2401–2403 compare exact program/route, layout, texture/sampler, viewport,
all fixed uniform bits, native constants and texture scales, with pass/clear
barriers. It changes no GL calls or admission/lifetime policy. A warning-free
build and host exact-key/barrier sanitizer tests pass; device evidence is
pending. Its allocation and file IO overhead excludes any FPS-baseline claim.
The completed actual run and named CPU capture retain 382,675 samples and
matching SELF/ELF/source/archive/cache. Application absence, run-for completion
and exact configuration restoration are checked; guest exit code is unobserved.
All three frames contain 575 selected draws, 573 same-epoch edges and **43
fully compatible edges** (39 native). None has contiguous array geometry;
only three compatible edges have an aligned existing owned view. The 43
repack opportunities still require extra staging/ownership qualification.
These conservative full-key counts bound this form of batching to about
7.5% of draws; they do not establish savings or authorization to merge.
Repeated state-family reuse may have more hits, but is secondary to the
large admission/submission overlap trial. Texture/sampler state alone changes
on 230 edges in each frame. No field comparison is relaxed by this observation.

Desktop `jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v138-20261013` retains
`draw-adjacency.tsv`, its analysis, raw `CPU-frame2401/cpu.rzr`, own symbols,
qualification and 313 verified artifact hashes. Its FPS is not a performance
baseline. GPU136 remains the latest separate actual raw SGX capture.

## First streamed scheduler: actual CPU139 is slower

The first private scheduler passes strict host concurrency, sanitizer and
ARM object checks, including demand claiming, exceptions, delayed reservations,
pause/join/resume around existing fallback and frame cleanup. Actual code keeps
the original per-call FP/errno behavior and raw worker FP boundary; healthy
per-draw state installation is absent. A control-mode guard checks future
proofs after interleaved GL/fallback work. The fixed metadata sublimit remains
64 KiB within the unchanged 64 MiB heap, with two existing workers and queues.

Actual CPU139 completes run-for, leaves no owned application, restores exact
configuration and retains 301,258 PC samples with its own SELF/ELF/source/cache.
Eight uncaptured, pre-diagnostic frame reports at 2161–2371 average **4.385 FPS**
versus CPU133's **5.6325 FPS**; medians are 4.42 and 5.605. These unpaired
normal runs show a negative candidate observation, about 22.15% lower mean
FPS, rather than a qualified causal effect size. This version is not adopted.
Its separate audio-active GPU140 run completes with application absence,
exact configuration readback and HUD restoration. The 27,215,404-byte SGX
loads with zero native data errors and warnings; SQLite export is unsupported,
and GUI replay/pixels remain unverified. Own SELF/ELF/source/archive/cache and
803 verified artifact hashes are retained in Desktop
`jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v140-20261013`. CPU139/GPU140 are
the latest actual pair; they preserve this negative experiment for inspection.

The three bounded heap diagnostic frames record 114 samples, up to 31,532,528
bytes in use and at least 13,068,816 free in obtained heap blocks. Metadata for
575 draws is 20,872 fixed bytes. Runtime allocator overhead is included in the
samples; this is not an exhaustive concurrent peak or production qualification.
Those diagnostic frames are excluded from timing comparisons. CPU139 retains
329 verified artifact hashes in Desktop `jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v139-20261013`.

The next bounded scheduler candidate lets the renderer prove queued future
work while waiting for a required draw already running on a worker. The first
scheduler instead blocks in that case even if queued work remains. Useful work
may regain renderer participation without globally joining admission first;
otherwise waits still block. Direct mutex/CV symbol sample shares are small,
and module-only hits do not establish syscall time. No specific cause or
saving is proved by these observations. Original proof, command order, fallback,
FP/memory/pacing policies and two-worker count remain binding.

## Effective inputs, configuration bundles and actual GPU timing

The cooperative scheduler handoff passes strict host/sanitizer and ARM object
checks, but has not been linked or run in JSRF. Work now prioritizes the user's
GPU timing and large draw/copy-removal requests. A separate observer compares
exact linked uniform/texture/native dependencies while preserving sampler
alias effects, geometry/feedback/pass barriers and command order. Its strict
host/sanitizer and ARM object checks pass; old TSV masks alone cannot predict
the new effective edge counts.

CPU143 combines the pinned DRAW flag, corrected array-first pointers and this
three-frame observer. Observer frames2401–2403 are diagnostic, excluded from
FPS comparisons. It retains the CPU133 algorithm, original upload and pool
separation; no batch merge, fused/hot proof or native key-search row is enabled.
Hardware pixels, overfetch, memory and whole-game qualification remain open.

Actual GPU141 requests hardware PMON group45/high sampling before a later SGX.
The native loader rejects job-active correlation; draw timings are unusable.
SGX141 loads with zero native data errors/warnings, with GUI/replay unverified.
Both raw files, matching symbols and 780 verified artifacts are retained.
The [vitaGL review](2026-10-13-m16-vitagl-flags.md) records all flag families,
the pinned/newer README boundary and the next compressed-upload copy-removal
bundle. It does not assume that every advertised flag removes current hot work.

CPU143 completes with 359,328 PC samples, exact configuration restoration,
application absence and 363 verified artifact hashes. Its pre-diagnostic mean
is 5.12875 FPS versus control133's 5.6325 in unpaired warm windows; reject the
DRAW flag. Linked-input selection gives the same 43 compatible edges in each
575-draw frame, with no unknown dependencies. The 230 texture-only splits
remain live-input differences. Next large-work candidates are ordered
multi-material batches and exact accepted-proof reuse, alongside mapped
compressed-upload staging removal. None is adopted or presumed to reach 60 FPS.
