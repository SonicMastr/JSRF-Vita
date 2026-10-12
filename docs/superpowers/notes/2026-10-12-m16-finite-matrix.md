# Bounded finite point-transform experiment

Actual public CPU v59 attributes 6,930 / 243,338 PC samples (2.85%) to
`matrix::transformed_point`. These shares are not exclusive timed costs.
The public helper retains the original M9-D5/D6 expression:
`(x * row0 + row3) + (y * row1 + z * row2)`.

A private candidate classifies the nineteen input float encodings before
arithmetic. Absolute encodings at or below `0x49742400` (1,000,000.0f) cannot
overflow the products or sums. In that domain it evaluates the same grouping
with ordinary scalar VFP, avoiding per-operation SSE NaN repair. Larger,
infinite and NaN inputs use the complete original Float4 expression, preserving
M15-D13's operand priority and invalid-result bits. This eligibility bound
never rejects a transform. No NEON floating arithmetic, reassociation,
fast-math or fused arithmetic option is enabled.

Independent original and candidate translation units use the actual game
core's `-O3 -ffp-contract=off` settings and immutable Float4 headers. Initial
unrun -Os build logs are retained separately; they are not measured evidence.
On the device, 49,282 cases match every output bit: special values in every
input position, random raw combinations, signed zeros, underflow, NaN payloads,
invalid operations, input preservation, output guards and matrix/output
overlap. Both FPSCR.FZ settings are checked and the original FPSCR is restored
exactly. Core-0 affinity reads back 65,536; the ending ARM clock is 333 MHz.

Nine alternating rounds each transform 256,000 ordinary finite points.
Identical-code RED medians are 190,404 / 190,443 us (-0.0205%); the unchanged
five-percent gate fails as expected. GREEN medians are 190,653 / 131,484 us
(31.0349%) and pass. These are local transform costs, not a frame-rate gain.
Own ELF/SELF, source, reports and hashes are indexed in Desktop/jsrf-razor.

Private actual CPU v63 and separate GPU v64 complete fifty virtual seconds
with unchanged draw counts and guest peaks, exact restored configuration
and application absence. The clean own-SELF CPU export has 232,407 samples
over 579.069 ms, 7,272 unresolved and 1,250 named functions. Matrix sample
share falls from v59's 2.85% to 2.14%; those are sample statistics, not timed
costs. CPU garage windows are 15.05/15.24/15.11 FPS, while uncaptured GPU
windows are 15.24/15.14. No material whole-game gain is established.

Allocated CPU text grows 644 bytes versus ordinary public v59; data/BSS stay
unchanged. The 15,346,056-byte SGX loads with zero native errors/warnings;
GUI/replay is unverified. Own trace/binaries/source/cache provenance/hashes
remain available. The public matrix helper stays unchanged and this candidate
stays private. Production images/hashes/audio/memory and stable60 remain open.
The global Float4 NEON experiment remains rejected; this does not revive it.
