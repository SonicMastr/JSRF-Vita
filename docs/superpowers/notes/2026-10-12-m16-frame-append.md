# Frame-arena copy optimization

The original append calls allocate, which value-initializes the complete
range, then copies the payload over those bytes. The new append reserves
with the same alignment, size checks, 1.5x growth and MiB classes, initializes
only padding, and constructs the payload with vector insertion. Allocate
continues zero-initializing its storage. No guest pointer or mutable scratch
is retained, and no queue, memory budget or shader arithmetic changes.

An owned arena slice takes the allocation/copy path, retaining a source offset
across growth. A new regression failed when the source pointer was retained
across reallocation, then passes for both fitting and growing capacities.
This also avoids supplying a vector's own range to insert, which the
[C++ sequence requirements](https://eel.is/c++draft/sequence.reqmts#37)
exclude. Ordinary guest/scratch source ranges keep the single-construction
path. The six focused frame-list cases pass 75 assertions.

Independent original/candidate translation units replay 58 owned vertex/index
ranges from 29 captured draws: 404,484 payload bytes and 404,492 padded bytes.
The corrected v2 candidate passes 93 device checks covering owned-slice
copies with and without growth, range offsets/sizes, all arena bytes,
padding, allocate behavior and capacities. The separate quick host run
passes 8,320 checks, including oversized-append failure preservation and
mixed alignment/growth cases. The public ownership test mutates the source
after append and checks that frame bytes remain unchanged.

Nine alternating 100-repeat device rounds take 779,875 us originally versus
595,375 us with corrected insertion: 23.658% faster. The identical-code RED
control takes 788,216 versus 787,476 us, 0.094%, failing the unchanged 5% gate.
Both record ARM 333 MHz before/after, check caller core 1 through the getter and
verify affinity restoration. SDK dependencies are external; no clock setter
is called. Frozen source, own SELF/ELF, original input hashes and timings
are under Desktop/jsrf-razor with its index.

Actual JSRF CPU80 uses the corrected public FrameList body and the source-built
installed-equivalent vitaGL baseline. Its own clean PC trace resolves 1,308
functions over 780.192 ms. The uncaptured frame2401 report is 3.22 FPS versus
3.20 in CPU75; this small exploratory difference is not a meaningful whole-game
gain. Two complete renderer scopes average 202.977 ms versus CPU75's single
209.935 ms scope. Capture durations and child counts differ; normal poll-script
scene identity is unverified. No exclusive CPU cost, protected-scene FPS or
stable 60 result is inferred. Matching allocated ELF sections grow .text by
384 bytes, with .data and .bss unchanged.

GPU81 runs actual JSRF with audio active and the same corrected body/base
archive, saving a 26,964,124-byte SGX at display frame2460. Razor's native
loader reports zero errors and warnings; GUI replay and pixel correctness
remain unverified. Both runs finish their requested 210 host seconds, leave
the application absent and restore configuration exactly; GPU81 restores its
private HUD wrapper. Their own SELF/ELF/source/archive/cache/hashes are retained
under Desktop/jsrf-razor. CPU78/GPU79 are separately retained prototype trials
before the owned-slice correction, using private scratch-memory vitaGL.

The public Razor-OFF Vita build is warning-free and uses the installed archive.
RHI now links the absolute archive returned by find_library, so its verified
cache identity and actually linked library agree. Images/hashes, memory,
audio reference and production qualification remain open. The vendor-library
switch stays private.
