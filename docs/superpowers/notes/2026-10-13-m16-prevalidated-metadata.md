# Rejected immutable metadata hoist

The private admission trial checks whether immutable NV2A instruction metadata
can be validated once when its owned shader snapshot is created. The active
renderer remains vitaGL/GLES2; neither candidate is adopted or promoted into
an actual JSRF build.

The original [interval proof](../../../libs/xshader/src/vertex_domain.cpp)
checks opcodes, destination/input/constant indices, source kinds and swizzles
on every instruction of every input group. The trial copies that exact
predicate into the snapshot constructor, stopping at the first END. It also
validates unused operands. A malformed snapshot still calls the original
proof, preserving the first rejection reason. Missing END remains an
execution-time failure.

The fast proof removes only those metadata guards. Numerical operations,
rounding, source fetches, relative addresses, intermediate bounds, point-size
and RCC policies stay unchanged. No verdict, transformed vertex or guest
memory is cached. The extra snapshot flag is private; any future integration
of that layout must apply the same header to every consumer.

## Device results

The replay uses the 29 captured JSRF bindings, core 1 at the existing 333 MHz,
alternating original/candidate timing order, FZ off/on and both RCC policies.
Qualified coverage remains GPU26/CPU3; unqualified coverage remains GPU18/CPU11.
Each run passes 93,118 checks covering decisions, first reasons, source bytes,
full FPSCR and errno, including warm relative proofs, malformed unused operands
and metadata before/after END.

| Trial, qualified FZ totals | Original us | Candidate us | Raw reduction |
|---|---:|---:|---:|
| v1 identical original control | 33,642,913 | 33,716,619 | -0.22% |
| v1 removed runtime metadata guards | 33,558,503 | 35,121,913 | -4.66% |
| v2 identical original control | 34,139,288 | 34,218,715 | -0.23% |
| v2 retained compiler bounds assumptions | 33,703,329 | 35,511,726 | -5.37% |

The first candidate loses performance despite removing checks. The second
retains the same already-validated predicate as a GCC unreachable assumption
in the fast instantiation, testing whether lost compiler bounds knowledge
explains the result. It also loses. The cause of the regression is not proved;
do not infer that the removed checks alone caused it.

Both candidates fail the unchanged 5% local gate. No new actual-game capture
is warranted for these failed candidates. The existing actual JSRF CPU123/GPU124
[captures](2026-10-13-m16-constant-query-cache.md) remain available; a captured
binding replay is not an actual JSRF performance test or an FPS result.

The corrected RED/GREEN builds are warning-free. The initial v1 build failure
was GCC's vector initializer-list warning in the added tests; the tests now use
push_back. The first v2 generator emitted an empty assumption predicate and
was corrected. The initial v2 GREEN launch attempt used incompatible PowerShell
assembly loading and never launched the probe. Its retry used the same frozen
SELF/ELF through Windows PowerShell. These failure logs are retained.

The four external packages under
`Desktop/jsrf-razor/JSRF-Razor-prevalidated-domain-v{1,2}-{red,green}-20261013`
contain their own SELF/ELF, sources including the private snapshot header,
build/run logs, qualification and verified SHA-256 inventories:
23 / 23 / 24 / 27 files respectively. The reference statements match the public
source at `9be9929`; the locale-based generator changed two section symbols
in comments. All probe runs are terminal and only the devkit shell remains.

## Read-only declaration envelope census

A separate observer retains each draw's actual bound constants and the
declaration's padding: FLOATn missing lanes are zero with W one; UBYTE4N lanes
are [0,1]; undeclared inputs and constants are zero. Active float lanes receive
a symmetric envelope. It checks whether the captured bytes fit the envelope
and calls the original whole-program proof once. This differs from the earlier
unsuccessful envelope that also made all constants broad.

| Active float bound | Fitted successful proofs | Also admitted by original binding guard |
|---|---:|---:|
| 2^4 | 4 / 29 | 4 / 29 |
| 2^8 | 25 / 29 | 24 / 29 |
| 2^16 | 23 / 29 | 22 / 29 |
| 2^24 | 12 / 29 | 11 / 29 |
| 2^62 | 0 / 29 | 0 / 29 |

At 2^8, original GPU cases10/27 still fail the wider proof. Case17 illustrates
why this census cannot replace binding classification: its exceptional bound
constant fails the original bit guard even though this interval proof succeeds.
Cases20/23 remain RSQ failures. All existing constant/input bit guards remain
mandatory. A tighter fast envelope must retain the original path outside it,
without narrowing the supported API domain.

This is only a reuse/safety census. It establishes no FP/errno preservation,
timing, GPU images, new coverage or actual JSRF gain. Skipping repeated arithmetic
may change sticky floating-point flags, and the observer does not qualify that.
The source, raw output and per-draw summary remain private under `jsrf-razor`.
