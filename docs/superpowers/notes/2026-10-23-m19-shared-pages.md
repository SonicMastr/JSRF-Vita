# M19: the guest memory the draw and the update share (2026-10-23, PC measurement)

Question: what would it take to make `--draw-thread overlap` exact? Spec M19-D6 measured 67 pages both threads write and
stopped there. This note measures which *words* are shared, classes them, names them, and costs the two page-table designs
from the census's own counts. PC only, no device. The diagnostic is `--overlap-page-census <file>`
(`host_native/runtime/page_census.{h,cpp}`, README), off by default, and needs a build with
`-DJSRF_RECOMP_TRACK_WRITES=ON -DJSRF_RECOMP_TRACK_LOADS=ON` (the loads hook, `game::recomp::g_load_hook`, exists only in
that build; the translation then runs over `TrackedMemory`).

## Method

A window is one draw job together with the update that overlaps it (draw N, then update N+1 up to the next post). Inside
a window every translated store and load is reported with the thread's role (the update on the game thread, or the draw)
and, for a store, the return address of the hook (the translated function that stored; resolved through DbgHelp). Each
4-byte word gets four bits per role: written, read, and whether its *first* access in the window was a read. At the
window's end each word is classed:

| Class | Rule | What it needs |
|---|---|---|
| snapshot | update wrote it, draw read it, draw did not write it | a copy at the post |
| scratch | both wrote it, neither thread's first access was a read | a private copy each, no merge (like the matrix stack) |
| reverse | draw wrote it, update read it, update did not write it | ordering: the update needs the draw's result (a true dependency) |
| mixed | both wrote it and some thread's first access was a read | ordering or a merge (a true dependency) |

A line (64 bytes) or page both threads touch whose words never meet is false sharing and is counted apart (316 lines a
window); the 2026-10-20 page measurement counted those as shared.

Two runs, frames 1171-1441 of `fast_route213` (the New Game intro flyover, game+0x87E4 as the frame counter), `--renderer null`:

- **serial** (`--draw-thread serial --replacements none`): the hooks go in before the native hot paths and the
  overrides check for a write observer, so every game function runs as its translation and is seen. The draw runs on the
  worker after the post, then the update: exactly the accesses overlap would run concurrently, in a fixed order. 271
  windows. This is the census of record. Its one artifact: the worker impersonates the game thread, so draw and update
  share the game's guest stack and the matrix stack, which overlap gives each thread its own copy of. Those two regions
  are listed apart.
- **overlap** (`--draw-thread overlap`, normal mode): the hooks go in after the hot paths (overlap needs the native late
  walks), so the native hot paths and decompiled rows are invisible. 207 windows. A cross-check only.

Not seen by either run, because nothing hooks them: the D3D front and every other `xmem::host` caller (the front reads
guest vertex, index and texture memory on the draw thread), the native hot paths and decompiled rows in the overlap run,
and the kernel. The overlap run saw 48% of the serial run's update loads and 57% of its draw loads
(116.8k/245k and 164k/286k a window), the rest being native or decompiled code.

Raw reports (game data: addresses, counts, and 64 bytes of memory at the top lines) are outside the repository,
`C:\Users\jaylo\jsrf-census\census_serial2_v4.txt` and `census_overlap_v4.txt`.

## What the census counts, per window (serial, 271 windows)

| | update (game thread) | draw |
|---|---:|---:|
| stores | 133.0k (570 KB) | 189.3k (953 KB) |
| loads | 244.7k (992 KB) | 286.3k (1291 KB) |
| accesses | **377.7k** | **475.6k** |
| distinct 4 KB pages stored to | 114 | 118 |

68.5 pages a window are written by both (the 2026-10-20 measurement: 67), 42.5 pages hold a word the update wrote and the
draw read. Words in each class, a window's average (the sum over 271 windows divided by 271), outside the guest stack
and the matrix stack:

| class | words a window | bytes |
|---|---:|---:|
| snapshot | 968 | 3.9 KB |
| scratch | 525 | 2.1 KB |
| reverse | 334 | 1.3 KB |
| mixed | 134 | 0.5 KB |

The guest stack (2 pages, 190 scratch words a window) and the matrix stack (125 scratch words) are the serial artifact. The
overlap run shows them at 0 shared words in every class, as it should: the draw thread has its own stack, and the
matrix stack copy of M19-D4 holds.

## The distinct shared set (union over the 271 windows, not a window's)

| class | distinct words | bytes | pages |
|---|---:|---:|---:|
| snapshot | 2499 | 10.0 KB | 73 |
| scratch | 1084 | 4.3 KB | 8 |
| reverse | 666 | 2.7 KB | 37 |
| mixed | 234 | 0.9 KB | 48 |
| **true dependency (reverse + mixed)** | **900** | **3.6 KB** | **61** |

By each page's worst class (outside the two handled regions): **106 pages touched by both threads in some window: 40
snapshot-only, 5 scratch, 61 with a true dependency.** All 106 pages' shared words total about 18 KB (4483 words, a word counted once per class). The sharing is
sparse: a page-granular design (the 2026-10-20 reasoning) copies and tables 424 KB of address space for 18 KB of shared
words, and 85,659 line-windows of false sharing.

## The top shared pages, named

Names come from the writers (the translated function that stored, from the hook's return address), Ghidra
(`decompile_function` of `0x000C29C0`, `0x000C2FE0`, `0x001BABA0`, `0x0014C300`), the override lists
(`game/overrides/*.inc`) and the M18 facts note (`docs/superpowers/notes/2026-10-18-m18-game-thread-facts.md` §readers).
"s/c/r/m" are distinct words (snapshot, scratch, reverse, mixed).

| Page | s/c/r/m | Class | What it is |
|---|---|---|---|
| 0x08019000 | 372/28/187/6 | snapshot + true | emitter/particle objects (by the facts note's readers): update `0x00062F50` writes, draw `0x00064E30` reads; the 187 reverse words' writer is not resolved (outside the top writers kept) |
| 0x08010000, 0x08016000, 0x0801F000 | 311/36, 168/18, 75 | snapshot | the same emitter objects (0x08010000-0x08020000), the update writing positions and state |
| 0x05BF0000, 0x05D3F000 | 0/320/0/0 each | scratch | the transform scratch (`0x001BA950` matrix::store from both threads); the 19 scratch users already join the draw (`scratch_lock`) |
| 0x00231000, 0x00232000 | 0/176, 0/184 | scratch | a static output buffer of the MMATRIX point transform `0x001BABA0` (update) and the vector helpers `0x0014C300`/`0x0014C4C0`/`0x00014370` (draw); each writes before it reads |
| 0x05EEB000, 0x05EEC000, 0x05EF4000, 0x05EE9000 | 168, 135, 87, 74 | snapshot | object pose and matrices: `math::add_scaled_in_place` `0x0014C730`, `matrix::transform_point` `0x001BAB20`, `0x0005DAB0` (update) against the draw's pose readers |
| 0x05E9D000-0x05EB6000 (26 pages) | 31/0/18/11 each | **true dependency** | the billboard group's records (below) |
| 0x0020C000, 0x00265000 | 0/0/1/0, 1/0/0/0 | reverse, snapshot | the stage visibility word `0x0006A970` writes and `0x0006C640` reads; the render stage mode `0x00159700`/`0x00159860` against `0x0015F860` |
| 0x05ED9000-0x05EE8000, 0x00251000 | mixed, 1-6 words a page | true dependency | the task nodes' sort links (`task::radix_pass_descending` `0x00012A20` in the draw against the list code `0x0001D950`, `0x000BDE30` in the update; the run-list hook already joins list changes); the material record `0x0005C840` |

**The true dependencies are one structure.** 646 of the 900 words (26 of 61 pages) are the billboard group's records,
written by the draw's visibility pass `0x000C29C0`/`0x000C2FE0` and read by the update `0x000C2480`/`0x000C2420`: record
+0x30 (flags, the draw sets bit 0 and bit 4), +0x48 (camera distance, a float), +0x4C (the visibility state 0-3 the
device's visibility query returned, `[wrapper+0x9C]`). The update of tick N+1 consumes what draw N computed. In
overlap it reads the previous draw's value, or a half-written one. The next largest are the task sort links (about 25
words) and a handful of single words (the stage visibility, the material record, one kernel word at 0x02004000).

## Cost of the designs

Numbers from the serial census: a window's accesses above, 3 cycles each at 444 MHz (an L2-resident 160 KB table),
1 GB/s for copies.

| Design | Accesses | Cycles | ms |
|---|---:|---:|---:|
| (a) page table on the draw thread (loads and stores) | 475.6k | 1.43 M | **3.2 ms** a frame, 12% of the draw's 27 ms |
| (b) page table on the update thread (the update writes shadows, copied back at the post) | 377.7k | 1.13 M | **2.6 ms** a tick, 20% of the update's 13 ms; a copy-on-first-write of 114 pages a tick (0.46 ms) |
| (c) copy volume at a post | 570 KB stored by the update; 114 pages = 456 KB | | **0.46 ms** for every page the update wrote; **0.17 ms** for the 42.5 pages the draw reads; 13 KB if copied by line |

(a) and (b) count only translated accesses. The D3D front's reads, and (b)'s extra work for the draw side, are not in
them (open problems). With the 30 fps / `--catch-up 2` plan, the update thread runs two ticks per presented frame:
(b) makes it 2 x (13 + 2.6) = 31.2 ms against 33.3 ms, and the draw thread's 27 ms stays untouched; (a) makes the draw
27 + 3.2 = 30.2 ms and the update 26 ms. Both fit, neither with room.

What no table solves: the 900 true-dependency words. A table gives the draw the state at the post (snapshot) or each
thread a private copy (scratch); neither lets the update see a value the draw has not computed yet. They need ordering.

**Which design the census favours: (b), and cheaper than either in the end.** The draw thread is the limiter, so (b)
spends its cycles on the thread with slack, and it leaves the D3D front and every draw-side native walker on direct
access. The census also shows that the table is a poor fit for what is shared: 106 pages, 18 KB of words. A design
that exploits that (snapshot copies of the 40 snapshot-only pages and the snapshot words of the others, a private
copy of the 5 scratch pages, no per-access table) would cost 0.2 to 0.5 ms a post, but it needs the shared set to be
a stable address set. This census saw one scene (the intro flyover); the 40 snapshot pages are heap object arrays
(0x05EEB000.., 0x08010000..) whose addresses move with the allocator. A table does not care where the data is; a fixed
set of ranges does. That is the question the next measurement should answer, with a second scene.

**The one thing that could sink it: the billboard visibility feedback.** 646 words a single structure, update tick N+1
reading what draw N computed through a device query. Exact overlap means the update's `0x000C2420`/`0x000C2480` joins
the draw (a hook like the run-list one), and if the billboard update runs early in the tick, overlap collapses back to
serial; or accepts that visibility lags one draw, which is not exact. How early in the update `0x000C2480` first runs is
unmeasured.

## Open problems

1. **Unhooked accesses.** The D3D front (vertex, index and texture reads through `xmem::host`) and, in the overlap run,
   the native hot paths. A table on the draw thread (design (a)) would have to change the front; a table on the update
   thread would have to change the update's native bodies (task walks, collision gather, billboard group update,
   attachment). Count those before choosing.
2. **One scene.** Only the intro flyover (frames 1171-1441). Dogenzaka and the garage are not measured (the user's
   direction is the heavy window only), and the heap pages move between scenes.
3. **Window shape.** `--catch-up 2` makes a window one draw and two updates; the update-written set and the true
   dependencies grow (up to twice, not measured).
4. **Billboard join point** (above).
5. **Overlap-run differences.** The overlap run's draw stored 256k words a window against the serial run's 189k; its
   window count (207) differs from the serial run's 271 because game frames are not one-to-one with posted jobs there. It
   is a cross-check of regions and orders of magnitude, not of counts.
6. **The 2026-10-20 numbers.** That measurement found 161 pages stored by the update and 6.0 MB of stores; this one finds
   114 and 570 KB in the same window. Its diagnostic was not committed and its method is not recorded beyond the spec's
   paragraph; treat the census here as the reference.

## Reproducing

```
cmake -S . -B build/x64-track -DJSRF_RECOMP_TRACK_WRITES=ON -DJSRF_RECOMP_TRACK_LOADS=ON   # in the x64 dev shell
jsrf-native --xbe default.xbe --draw-thread serial --replacements none --renderer null --hidden-window --mute \
  --input-script tests/integration/inputs/fast_route213.txt --run-for 170 --userdata <dir> --overlap-page-census <out>
```

The report is a text file: `TOTALS`/`EVENTS`/`WINDOWSUM`/`CLASS`/`REGION` lines, `L` (every shared line, with the words
ever in each class as bit masks), `P` (every shared page) and `DETAIL` (the top pages with their top lines, 64 bytes of
memory each, and their writers). Tests: `tests/native/test_page_census.cpp` (the classes, line crossing, false sharing,
the report, and, in a loads build, a `game::recomp::load32`/`store32` landing in the census).
