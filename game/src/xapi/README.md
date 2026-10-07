# XAPILIB's heap and virtual memory

The heap every allocation of the game goes through, decompiled into portable C++ (spec `docs/superpowers/specs/2026-10-06-m11-heap-design.md` §4). In the XBE it is XAPILIB's copy of the NT 5.1 RtlHeap, with 16-byte entries (heap survey `docs/superpowers/notes/2026-10-06-m11-heap-survey.md`). `XapiInitProcess` (0x0014AE08) creates the process heap at the XBE's entry and stores it at 0x0027DCD4; the CRT's `malloc` family (`game/src/crt/`) and XAPI's `LocalAlloc` and `HeapFree` call into it.

| File | Functions |
|---|---|
| `heap.h` | The layout (HEAP, segments, entries, uncommitted ranges, the free lists) and every declaration with its address |
| `heap_blocks.cpp` | Free-list linking, `RtlSizeHeap`, a block's extra area, and `insert_free_block` |
| `heap_ranges.cpp` | The uncommitted-range records: take, return, insert pages, release a segment |
| `heap_segments.cpp` | Coalescing, committing pages, a segment's initialization, decommitting, growing a block in place |
| `heap_core.cpp` | `RtlCreateHeap`, `RtlDestroyHeap`, `RtlAllocateHeap`, `RtlFreeHeap` and the heap's extension |
| `heap_realloc.cpp` | `RtlReAllocateHeap` |
| `heap_api.cpp` | XAPI's wrappers: `GetProcessHeap`, `HeapFree`, `LocalAlloc`, `LocalFree`, `HeapDestroy` |
| `virtual_memory.h`, `virtual_memory.cpp` | XAPI's `VirtualAlloc` and `VirtualFree` |

The kernel calls (virtual memory, the heap's critical section, the last error) go through `game::kernel` (spec M11-D2). Paths no caller in the game takes (heap survey §8) stop the program through `game::unreachable` with exit code 6 (spec M11-D4). The rows are in `game/hybrid/src/replacements.cpp`; unit tests are `tests/game/test_heap_*.cpp` and `tests/game/test_crt_malloc.cpp`.

## Checked in the game

Most rows are marked `lockstep_only` (spec M11-D3): they call the kernel or rebuild free lists, so A/B cannot run the original beside them. They are checked by the hash comparison instead: a run with every real replacement matches a pristine run's hash log, both with `--stack-scrub` (spec M11-D8), for 120 virtual seconds of `tests/integration/inputs/new_game.txt` (7,193 frames, 2026-10-06). Five rows only read, or write memory a footprint names, so A/B compares them: `block_size` (`RtlSizeHeap`), `extra_stuff`, `return_uncommitted_range`, `process_heap` (`GetProcessHeap`) and `_msize`. A row's A/B entry is reached only when original code calls it. With every replacement on, the only callers of `block_size` (`_msize`) and of `return_uncommitted_range` (the range and decommit helpers) are replaced, and their C++ calls the C++ directly, so A/B never sees those two; `extra_stuff`'s only caller, `RtlReAllocateHeap`, is never reached. `integration_diff` lists the three in `kNotReached` (`tests/integration/test_diff.cpp`). They were compared on every call in a 120-second run made while the heap's callers were still original (plan Task 3, 106 replacements): 61,950 comparisons with no difference (`process_heap` 60,602, `return_uncommitted_range` 1,321, `block_size` 27).

The CRT's `_atol` and its `isspace` (`game/src/crt/atol.*`, spec M12-D11) are compared by A/B: every-call A/B compared 1,054 calls of `crt::atol` with no difference (M12 plan Task 2). The first 60 virtual seconds of `new_game.txt` never call either, so `integration_diff` lists both in `kNotReached`; their unit tests are `tests/game/test_crt_atol.cpp`. `crt::atol_bytes` is the same parse over bytes the C++ holds, for the text printer's copies of digits the original made on its stack.

### Paths the game reaches

Measured once with a temporary counter build (2026-10-06, not committed), over `new_game.txt` (120 virtual seconds) and `integration_save`'s two runs (`save_game.txt` for 100 seconds, then `load_game.txt` for 85 from its save). All three reached the same paths and exited with 0:

- `RtlAllocateHeap`: an exact-size small list, the bitmap search, list 0, extending the heap (pages committed in a segment, and a new segment), a one-unit remainder absorbed, a split that is the segment's last block or is followed by a busy block, and a virtual block above the 0xFF00-unit threshold;
- `RtlFreeHeap`: a small list, list 0, decommitting a large free run, and a virtual block; coalescing with the block before and the block after;
- committing and decommitting pages, through `find_and_commit_pages` and `decommit_free_block`;
- `_msize` and `_calloc_crt`; `VirtualAlloc` and `VirtualFree`.

These paths were never reached in those runs. They rely on their unit tests:

| Path | Unit test |
|---|---|
| `RtlReAllocateHeap` (0x0014A12E): shrinking (the tail freed as the segment's last block, before a busy block, merged with a free block after it, and re-split past 0xFF00 units; never by one unit; a virtual block's tail pages), growing in place, moving (a normal block, and a virtual block with its settable value), a failed move, `HEAP_REALLOC_IN_PLACE_ONLY`, a null pointer and an oversize request; and `_realloc` (0x0017E64C) with a block | `test_heap_realloc.cpp`, `test_crt_malloc.cpp` |
| `grow_block_in_place` (0x00148A3C): into the free block after it (absorbing up to 2 units, leaving the rest free, merging the rest with a free block after it, within and past 0xFF00 units, taking a LAST_ENTRY block whole), into newly committed pages, a failed commit, and the refusals | `test_heap_segments.cpp` |
| `grow_block_in_place`'s commit that comes out too small: the commit covers the units missing, rounded up to whole pages, so it never does, and the branch has no test | none |
| `find_and_commit_pages` (0x00148435) walking from the range before to the block before the pages, and failing when the walk does not end there | `test_heap_segments.cpp` |
| `decommit_free_block` (0x0014910E): a run on a page boundary (the block before it becomes the last), the last entry inside the decommitted pages, a one-unit edge at either end | `test_heap_segments.cpp` |
| `RtlAllocateHeap` merging a split's remainder with the free block after it, and re-splitting past 0xFF00 units | `test_heap_core.cpp` |
| `insert_free_block` (0x00148897) splitting a run past 0xFF00 units | `test_heap_blocks.cpp`, and the two tests above |
| `RtlFreeHeap`'s branch for a run past 0xFF00 units, which only calls `insert_free_block`: coalescing never merges past 0xFF00, so only a lone block of 0xFF01 units under the decommit thresholds would take it | none of its own |
| `take_uncommitted_range` (0x00148261) making more records: the process heap's eight are enough | `test_heap_blocks.cpp` |
