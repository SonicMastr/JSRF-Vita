# Rejected vertex range proof cache

Actual JSRF v26's late-title PFT capture attributes 44.463 ms exclusive to
`vertex_intermediates_supported` across 370 observed calls. The garage PC
capture also places it among the largest resolved application functions.
PFT has one clock-frequency warning and covers only a partial window; these
numbers are not whole-frame costs or FPS evidence.

The private M16-D3 trial evaluates a bounded, renderer-owned cache of successful
input-range proofs. Binding bits and layouts are checked on every draw. Keys retain the
immutable shader snapshot, all bound constant bits and both domain options;
each input group must fit one complete previously proved enclosure. Separate
groups are never unioned. Failures are not cached. The renderer uses a fixed
floating-point environment and must clear proofs before changing it.

The cache stores at most 32 binding keys with eight groups each. A compile-time
check bounds fixed records plus 192 vec4 constants per key below 256 KiB on
supported hosts. It allocates lazily on the CPU heap, shares shader ownership,
and neither borrows frame/guest bytes nor copies vertex streams into CDRAM.
Existing GPU variant limits, 128-vertex scans, small-draw refinement, numeric
guards, shader identity, CPU fallback and production performance gates remain
unchanged. Logs expose cumulative hits, misses and retained keys.

## Isolated Vita trial

Both private probes freeze HEAD `14367d6`'s original admission function as an
independent reference. They compare 29 captured bindings under FZ0/FZ1 and
both RCC policies, including cold and warm calls, with 348 exact decisions,
failure reasons and unchanged source bytes. Timings alternate three rounds
of 20 full corpus passes and include the existing native CPU fallback for
rejected draws. Only the probe's calling thread is pinned to application
core 1; actual JSRF affinity and priority are unchanged. ARM remains 333 MHz.

| Layout | Qualified admission + fallback baseline | Candidate | Result |
|---|---:|---:|---|
| 32 separate group records | 3,573,348 us | 3,825,404 us | fails 5% gate; not adopted |
| 32 binding keys, eight groups/key | 3,634,753 us | 2,421,687 us | 33.37% lower; passes isolated gate |

The rejected layout churns at 60 hits / 1,360 misses per qualified round.
The second trial has 1,295 hits / 125 misses with 26 binding keys. No gate
was relaxed. API tests cover subset and wider ranges, changed constants and
signed-zero bits, exceptional input mutations, point-size and RCC policy,
failure recomputation, group/key eviction and snapshot lifetime. The candidate
desktop focused run passes 29 cases / 5,299 assertions, including GLES2 GPU
pixel cases. Production FPS, memory, hashes and audio qualification remain open.

Private artifacts, binaries and captured game bytes stay outside the repo:

- `Desktop/jsrf-razor/JSRF-Razor-proof-cache-v1-20261012`: rejected layout,
  own SELF/ELF, raw console/build logs, sources and archive identities.
- `Desktop/jsrf-razor/JSRF-Razor-proof-cache-v2-20261012`: passing isolated
  layout, own SELF/ELF, exact-decision and timing evidence, sources and identities.
- `Desktop/jsrf-razor/JSRF-Razor-GLES2-proof-cache-v1-20261012`: cached
  GLES2 backend device pixel qualification; completion recorded separately.
- `Desktop/jsrf-razor/JSRF-Razor-GLES2-GPU-vertices-v27-20261012`: matching
  actual JSRF candidate traces; completion and limitations recorded separately.

## Actual JSRF rejection

The cached Vita backend matches all 29 captured images exactly, keeps
GPU26/CPU3, passes 113 math/cache assertions in each FZ mode, and preserves
87 additional cold/warm decisions and reasons. Its 2 GPU cases pass 1,229,326
assertions. Shader arithmetic/source/cache identity is unchanged; this run
uses warm imports and observes no new compiler calls.

The fresh v27 actual JSRF candidate reports 4,469 proof hits / 93,210 misses
at guest frame 2400, or 4.58% reuse. This contradicts the high-reuse replay's
performance premise. The exact key includes current constants; game changes
and binding-key churn prevent most reuse. Adding lookups/copies on misses
therefore costs CPU work without a demonstrated game speed benefit.

Matched partial title observations also regress: v26/v27 frame 2221 report
2.51/2.42 fps; frame 2281 report 2.54/2.46 fps. At frames 2192-2198, reported
renderer execution ranges are 265-297 ms versus 283-305 ms. These are separate
profiling runs, not a production benchmark or final numeric performance gate.
The v27 PFT window mostly samples recording/game work rather than the v26
window's renderer work, so their exclusive totals cannot establish a speedup.
Native PFT export additionally reports illegal packets/dropped callgraph
fragments; its 374.220 ms window, 3,661 named records and 337 names are partial
hierarchy evidence. The garage PC export has no native errors: 57,152 samples
over 705.632 ms. `memcmp` accounts for 8.30% of these samples, versus 0.48%
in v26. This is consistent with costly constant-key comparisons, although PC
shares alone do not identify every caller or establish whole-frame durations.

Reject the integration on the real-game evidence. Restore the original public
admission/backend API and keep all candidate code, tests, SELF/ELF and evidence
outside the repository. Neither isolated pixel success nor 33.37% replay cost
reduction justifies adopting a slower actual-game path. Actual v27 finishes
at frame2998/run-for elapsed, with unchanged GPU86,227/CPU9,575 and guest peaks
100,737,024 reserved / 93,237,248 committed bytes. Configuration readback is
exact and the application is absent. Final proof counts are 6,994 hits /
157,648 misses. Its own binaries and candidate sources remain frozen despite
restoring the public path. Final trace diagnostics are in its qualification
file; the partial timed capture is not represented as clean.

The remaining captured CPU draws are explicitly identified: case17 has an
exceptional bound constant; cases20/23 reject their conservative RSQ ranges
at instructions51/58. Full NV2A/platform integration remains unfinished.

## Next measured opportunity: indexed references

A read-only parse of the captured U16 draw ranges finds that case20 references
278 of its 788 owned vertices, and case23 references only42 of286. Case17 uses
all840. `DrawCall::first/count` select indices, not the entire owned vertex run
(`draw_types.h`). The current owned CPU fallback transforms every owned vertex
(`native_vertices.cpp`), including unreferenced gaps.

A private first-use compaction prototype retains each referenced vertex's
exact bytes, remaps only the selected index sequence and resets first to zero.
All29 captured draws preserve bit-identical CPU fallback outputs at every
referenced index; source bytes remain unchanged. Qualified GPU admission stays
unchanged for both RSQ draws, so this is a fallback/stream-work opportunity,
not evidence of new GPU coverage. Raw vertex bytes for cases20/23 reduce from
37,824/13,728 to13,344/2,016. No additional numeric-domain admission is assumed.

Reports `capture-reference-coverage-v1.json`, `reference-compaction-v1.txt`,
their private parser/prototype sources and original capture digests remain
under the external profiling workspace. The initial offline diagnostic did
not establish hardware cost, native FZ parity or GPU pixels. The subsequent
[indexed-recording implementation and qualification](2026-10-12-m16-indexed-vertices.md)
records those device checks, valid U16/primitive/ownership tests and actual
JSRF CPU trialv29. It remains experimental: whole-game performance, host
memory, hashes/audio, fresh GPU trace qualification and full coverage stay open.
