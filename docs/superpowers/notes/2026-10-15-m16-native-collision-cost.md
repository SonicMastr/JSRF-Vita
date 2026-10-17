# Native collision processing: actual JSRF281 investigation

The GPU-only route remains unchanged: no numeric vertex admission or automatic
CPU vertex fallback. This experiment replaces game collision processing at
0x000163D0, a different CPU function. It does not replace rendering with CPU work.

## Why this function

CPU280's hottest named helper is translated store32 (6.57% of process PC samples),
with native::run_game_row4.81% and indirect dispatch2.99%. The main guest thread
is scheduled91.507% of the sampled wall interval. These aggregate shares are not
exclusive subtree durations or additive frame times. Read-only binary analysis
identifies0x000163D0 as collision candidate gathering: linked queries, mesh/group/
leaf AABB rejection, transformed vertices, packed triangle filtering and grid
candidates. Accepted triangles have29direct dword stores, optionally30for the
first output pointer, plus retained matrix/CRT call boundaries. This is a
measured context for stores, not attribution of all store32 samples to collision.

The existing private193 implementation was reused rather than rewritten again.
It keeps original stack/register/x87 residue, write ordering and helpers, with
conservative preflight for layouts, aliases and reserved selectors. Qualified
calls use plain native loops and inline dword writes. Others use the original
collision function before any guest write. This retained route is unrelated to
forbidden CPU vertex fallback.

## Validation and actual execution

Fresh host tests pass174 whole-memory/write-order/Cpu/x87/helper comparisons,
plus11 installed-dispatch comparisons with RET4 rejection and RET0 installation.
On Vita the preboot comparison probe passes before guest allocation; it restores
xmem base, write hook, floating environment and errno, and releases its storage.

Actual281 finishes the135second requested game interval. Counters report1719
calls:1672native and47retained original (97.266%native). Rendering reports77679
GPUdraws/0CPUfallbacks. App absent and device options/HUD restored. The monitor's
Razor software-breakpoint exit is followed by explicit game run-for elapsed.
This does not establish whole-game/hash/audio qualification.

Six complete sampled frame bars average173.728ms versus172.259ms in280.
Renderer scopes average72.464ms versus70.353ms, with3526versus4064observed draw
markers. These independent short windows show no qualified net gain. Candidate
run has9311samples/1.524%; its inlined stores change attribution, so outlined
store32 share6.57->6.21% is not exclusive subtree savings. No adoption follows.

## Investigation of the new native body

A debug-only -g1 compilation is verified by stripping debug information: the
whole object becomes byte-identical to the exact object used by captured281.
This permits source mapping without changing code or requesting a new trace.

Razor's SELF runtime run-function base0x810872C0 differs from ELF0x810312C0;
object run begins0x1D8. Address mapping uses verified function offsets/size4404,
not unadjusted runtime PCs passed to ELF addr2line. The rejected direct lookup
and corrected source evidence are retained privately.

5415of9311run PC samples (58.157%) map to candidate.cpp:96's six-shift validation
of every packed triangle's six two-bit selectors. Optimized line mapping,
inlining and sampling skid prevent treating this as an exact duration. It
nevertheless identifies real repeated work, beyond guessing from function names.

Private283 replaces six shift-loop iterations with one exact bitfield predicate.
Bits16,18,20,22,24,26 select the low bit of each two-bit field; a field has value3
iff both adjacent bits are1. All4096selector combinations and unrelated flag/
material bits pass1114112 independent helper/oracle checks. Existing174+11whole-
state tests pass. No preflight domain, ownership, alias rule, guest output,
helper boundary, budget or CPU vertex policy changes. The full mesh walk is
still present; no immutable-input cache or lifetime assumption is introduced.
Actual283 measurement follows; the test results alone do not establish a saving.

## Completed283 trial

The135second requested game interval completed with77,642GPU draws and zero
CPU vertex fallbacks. Counters report1,776 collision calls:1,729native and47
retained original (97.354%native). The app is absent; options and HUD are restored.
The sampled maximum-buffer capture has661,434samples across1,112.796ms, with
170,194module-only,79,766unresolved and10,718ambiguous samples. Check the raw
report for resolution limits; this is not a PFT function-duration trace.

Six complete frame bars average171.206ms versus173.728ms in281 and172.259ms
in280. Seven renderer scopes average71.441ms versus six averaging72.464ms
in281. Native collision run has7,236samples/1.094%, versus9,311/1.524% in281.
These independent short windows have different draw populations; no net FPS
gain, whole-game qualification or adoption is established. A viewed title/menu
probe is coherent; its readback precedes sampling and is not gameplay timing.

The main game thread is still scheduled93.320% of the interval, versus46.380%
for rendering. Leading named helpers remain store32(6.032%), run_game_row(4.745%),
RHI validation(3.338%) and indirect dispatch(2.942%). These PC shares are not
exclusive caller-subtree durations. Broad translation/native-boundary work
remains a larger target than this local selector predicate.

Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v283-20261014 contains
the usable CPU-pc-sample/cpu.rzr, exact SELF/ELF, comparison.json, completion,
probe and SHA256 inventory. Separate live279 GPU totals and invalid271 retain
their own identities. No new GPU trace belongs to283.

## Evidence

All game data/generated originals, SELF/ELF, raw CPU traces and images stay
outside Git. Desktop/jsrf-razor/JSRF-Razor-GLES2-gpu-only-measurement-v281-20261014
contains the sampled CPU trace, matching symbols, completion proof, source
profile and exact caveats. Private sources/tests/build logs are in the local
native-collision281-v1 andnative-collision283-v1 directories. No new GPU timing
trace belongs to these CPU trials. Separate official live279 and invalid
high/high271 retain their own identities.

## Adoption (fold of build417)

The 342 body is now `host_native/runtime/collision_gather.{h,cpp}`, installed by
`collision_gather_install.cpp` and logged as `native collision gather:
0x000163D0 with six retained helpers`. The counters and the preboot probe are
gone; the probe's coverage is `tests/native/test_collision_gather.cpp`, on
hand-built scenes. Installation rulings are in the native-hierarchy spec
("Adoption in the repository"). No new device measurement belongs to the fold.

A temporary local count (not committed, fold ruling R4) on the x64 desktop
`new_game.txt` route (60 virtual seconds, deterministic, every row on) saw 2,455
native calls and about 1,400 fallbacks, the fallbacks all after the garage loads
and all at one check: the worst-case output span (every triangle of the
hierarchy times the query count, plus one record) overlaps the object, the
frame, the matrix or the vertex buffer. The result is still exact (the fallback
runs the original), and `integration_native` and the Linux GCC run match the
hybrid host frame for frame. A tighter output bound would widen native coverage
but needs its own qualification.
