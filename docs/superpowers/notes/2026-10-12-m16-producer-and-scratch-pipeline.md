# Producer placement and scratch buffers after the queue repair

These are actual JSRF profiling trials on the devkit through host0, using
vitaGL/GLES2, the public recording-allowance repair and the private
exception-safe admission workers. The renderer uses core1 and workers use
cores 0/2. Shader domains, queue budgets, clock, priority and pacing limits
are unchanged. Source base is 321700a. Nothing here qualifies stable 60 FPS.

## Producer placement rejected

CPU89 pins only the recording producer to core0. The scheduler records its
405.200 ms exclusively on that core at priority 160. Frame 2401 reads 4.66 FPS
against unpinned CPU87's 4.79. The PC export is clean, but normal run-for
completion and affinity restoration are unqualified. No persistent final
restoration result was retained. The application is absent, configuration
is restored, and a later exact configuration readback passes.

CPU91 uses core2 and persistent shutdown diagnostics. Its producer records
499.945 ms exclusively on core2 at priority 160. The core2 admission worker
records only 0.159 ms; the core0 worker records 119.952 ms. Frame 2401 reads
4.64 FPS. The mean admission prepass is 100.980 ms, while the renderer's
recorded scheduled overlap within it averages 40.159 ms. Wall time includes
waiting and preemption; these are not exclusive function costs.

CPU91 stops its owned application after requesting the original automatic
affinity mask0 and reading back the old mask:

```
owner1073873395 expected0x0 rc0x40000 read0x40000 FAILED
```

The private helper logs this result before exit. The source accepts any
nonnegative setter result. It does not confuse the previous mask with an
error. Normal run-for completion and immediate restoration are unqualified;
the application is absent and later configuration readback is exact.

A separate devkit diagnostic restores mask0 successfully from both the
target and another thread while the target waits on a semaphore. It also
observes successful setters returning the previous mask. This establishes
neither an immediate transition nor the reason for unchanged readback when
the JSRF target is active. Its first version retains no payload output;
the second uses sceClibPrintf and a short attachment delay and completes.
Installed SDK System guide thread-affinity documentation identifies mask0
as automatic placement on the game CPUs. Header prototypes were checked.

Neither placement trial is adopted. Own PC traces, symbols, source, native
reports, failure diagnostics and hashes remain under Desktop/jsrf-razor.
CPU90 was built and frozen with the first helper but never launched.

## Scratch buffers with the repaired pipeline

CPU92 returns to the unpinned producer and replaces only the installed-
equivalent baseline archive with the existing USE_SCRATCH_MEMORY=1 archive.
Both archives come from local vitaGL revision
ed51b21c2882724e81ec77dc053a7927266922c6. The rotating pool's sizes,
alignment wrapper and reclamation protocol remain unchanged. The earlier
[archive inspection](2026-10-12-m16-vitagl-stream-buffers.md) establishes
serializer/cache compatibility and the changed objects. This removes
allocation/free work; it does not prove fewer copies or CDRAM bytes.

| Observation | Baseline CPU87 | Scratch CPU92 |
|---|---:|---:|
| Frame 2401 FPS | 4.79 | 5.79 |
| PC capture duration, ms | 785.329 | 548.644 |
| Complete renderer scopes | 3 | 3 |
| Mean renderer wall, ms | 200.422 | 160.375 |
| Mean admission prepass wall, ms | 81.961 | 48.378 |
| Complete draw-upload scopes | 2,261 | 1,878 |
| Mean draw-upload wall, microseconds | 53.245 | 33.477 |

The frame reading improves 20.877%; upload scopes are approximately 37.1%
shorter. These are differing capture windows on an unqualified normal
poll-script scene. The prepass reduction is not a change to its algorithm.
Do not infer exclusive CPU costs or production performance. CPU92 has
412,362 samples, 1,324 resolved functions and 95,819 module-only samples;
native PC diagnostics are clean. Allocated .text grows 188 bytes and .data
grows 8; other allocated section sizes are unchanged. Both guest arena peaks
remain 101,654,528 reserved /94,023,680 committed bytes. Host/CDRAM peaks
remain unqualified.

CPU92 completes its 210-second request, leaves the application absent and
restores configuration exactly. The Razor monitor's breakpoint exit-1 is
independently recovered from run-for completion and application absence.

Audio-active GPU93 uses the matching scratch/worker/queue configuration and
captures display frame2460. Its 27,194,764-byte SGX loads in Razor's native
model with zero data errors or warnings. SQLite export is unsupported, and
GUI replay/pixels remain unverified. Run-for completion, application absence,
configuration readback and private HUD restoration pass. The initial freeze
correctly rejected an incorrect expected baseline archive before writing its
output; the corrected freeze verifies the actual scratch archive.

Current-JSRF-Captures.md now links CPU92/GPU93 and each capture's own symbols.
Both retain SELF/ELF, source, archive, cache, native reports and hashes. Stripping
only private queue scopes reproduces the committed queue body exactly.
Production memory/image/hash/audio, protected-scene speed and a clean timed
PFT function timeline remain open. Scratch memory and workers stay private.

## Relative-constant proof experiments

A read-only host observer over 29 captured draws measures relative constant
queries up to 77 rows. Several programs repeatedly fold thousands of rows
across their 128-vertex groups. This is query-count evidence, not device cost.
Another observer gives every bound input/constant a symmetric envelope of
2^8, 2^16, 2^20, 2^24 or 2^62. None of the 29 programs certifies at any bound.
No generic reusable envelope is implemented.

A private NEON fold preserves ordered min/max and signed-zero ties; exceptional
endpoints keep scalar behavior. Independent endpoint-bit/FPSCR/errno and
admission/point/RCC checks pass 41,918 checks under FZ0/FZ1. Its qualified-mode
aggregate takes 36,723,964 us against 33,163,425, 10.736% slower. The control
improves only 0.665% and correctly fails the unchanged 5% gate. Reject the fold.
Its initial class-memaccess build failure is retained; the corrected build
is warning-free.

A separate lazy cache summarizes ordered eight-row blocks within each proof.
It retains original scalar folding for NaN/subnormal blocks, source validation,
enclosures and reasons. It passes 42,558 endpoint/flags/errno/admission checks.
The candidate takes 32,585,132 us against 33,183,216, 1.802% lower; its control
improves 1.035%. Both fail the unchanged 5% gate. Reject the cache. The initial
unused-parameter build failure is retained; corrected builds are warning-free.
Both experiments retain independent originals, own SELF/ELF, source, logs and
hashes. Neither was integrated into JSRF or changes public shader admission.

Next investigate actual draw submission/coalescing opportunities. The remaining
large source/binding validation and shader costs need structural evidence before
another small interval rewrite. Preserve all numerical and ownership contracts.
