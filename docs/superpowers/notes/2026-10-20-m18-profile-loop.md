# M18 profile-optimize loop (2026-10-20)

The user's ruling of 2026-10-20: no more A/B series; take the hottest game-thread functions from a Razor CPU capture,
optimize them, capture again to confirm they are no longer hot, repeat. Only the title flyover counts (fast_route213
frames 1171-1441, "heavy"); the Dogenzaka stage is no longer measured.

## How a round runs

- A Razor CPU-sampling SELF of one commit (Razor on, scopes off), frozen, and one capture of frames 1171-1441.
- Razor's PC samples carry no thread. Functions are classed by name: translated and ported game code, the D3D front and
  the library functions they call run on the game thread; the recorder, the renderer and the audio mixer do not. The
  game thread's ms a frame (the run's `thread census`) is shared out by sample counts.
- A hot function is read at instruction level: `cpu.db`'s `HitCount` table holds samples per address, matched to the
  capture's own `jsrf-native.elf` disassembly. The release ELF has no line tables.
- Library helpers are attributed through their callers' samples (every direct call site in the ELF). The 32-bit
  divide and `memcmp` turned out to be mostly off the game thread (the mixer, the GXM renderer, the recorder).

## Round 1 (captures p12, p13, p15; one capture each, about ±1 ms between captures)

The title flyover's game thread: 42.97 ms a frame (p12, main at b1821429), 39.92 (p13), 40.79 (p15, all six fixes).

| Function | p12 ms | p15 ms | Cause and fix |
|---|---|---|---|
| `plan_draw` | 2.67 | 2.34 | 68% on index_range's first load of a cold index list. The head of the list is now prefetched before `prepare()`. What remains is the scan's bandwidth: about 0.5 MiB of cold indices a frame at about 2.24 ms/MiB (M18 facts §5). |
| collision gather `run` | 1.36 | 1.05 | The qualification walk's leaves, first reads cold: leaf l + 2 and leaf l + 1's triangles are now prefetched. The triangle loop keeps the guest base in a register (6fd03378, after p15). |
| `snapshot_blocks_equal` | 0.92 | 0.67 | A NEON-to-core move tested each of the 17 blocks. The differences are now ORed and tested once. |
| `ResidentBuffers::note_named` | 0.38 | 0.11 | A `std::map` search at every resident draw (the review round's span map). The row is now written only when a span grows. |
| model walker, material record | 0.52, 0.53 | 0.46, 0.47 | The free `load32`/`store32` reloaded the guest base and the write hook after each store. Both now use one `DirectMemory` and take the `Cpu` restrict. |

Probed in the same round, not adopted: LTO (40.79 → 40.39 ms, inside the noise); clang 18 for the translation (+0.4%,
spec M18-D6); the translation built with the Dogenzaka-stage training profile (spec M18-D6's use arm). At `-Os` the
profile grew every translation unit 10-13% and the title's game thread went from 40.84 (p17) to 44.51 ms (p18), 9%
slower: on this core the larger code costs more instruction fetch than the profile's layout saves. arm-vita GCC splits
no function into hot and cold parts, even at `-O2` with the profile (no `.cold` symbol in either build), and the `-O2`
arm (p19) did not fit: the run logged `audio: no device (Couldn't create audio thread)` and dumped core before the
title.

## Where the title's game thread goes (p15, 40.8 ms)

| Pool | ms |
|---|---|
| translated game code (608 functions; the top 15 are 33% of it) | 13.0 |
| D3D front (577 draws; `plan_draw` 2.3, the rest 0.1-0.7 each over about 60 functions) | 9.1 |
| decompiled game code (matrix stack and rotations, transforms, keyframe search, ...) | 6.3 |
| other host and library code | 4.9 |
| native ports | 3.7 |
| bridges: `run_adapter` (XDK calls) 0.87; the typed game-row bridges, matrix rows about 1.2 | 3.1 |

The remaining hot spots are mostly dependent loads that cannot be removed exactly:

- the matrix stack's guest base → cell `0x264C04` → current matrix chain, in every matrix row;
- the draw walk's run-list pointer chase (`native_draw_walk`, about 12,400 tasks a tick visited);
- x87-exact float stores whose sticky flags need a VFP-to-core move (the billboard level's depth).
