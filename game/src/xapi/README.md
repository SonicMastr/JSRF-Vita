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

Most rows are marked `lockstep_only` (spec M11-D3): they call the kernel or rebuild free lists, so A/B cannot run the original beside them. They are checked by the hash comparison instead: a run with every real replacement matches a pristine run's hash log, both with `--stack-scrub` (spec M11-D8), for 120 virtual seconds of `tests/integration/inputs/new_game.txt` (7,193 frames, 2026-10-06). The four comparable rows were compared on every call in that run: 61,950 comparisons with no difference (`process_heap` 60,602, `return_uncommitted_range` 1,321, `block_size` 27; `extra_stuff` was not called). `integration_diff`'s A/B pass covers only the first 60 virtual seconds, where `process_heap` alone is called, so it lists the other three in `kNotReached` (`tests/integration/test_diff.cpp`).

### Paths the game reaches

Measured once with a temporary counter build (2026-10-06, not committed), over `new_game.txt` (120 virtual seconds) and `integration_save`'s two runs (`save_game.txt` for 100 seconds, then `load_game.txt` for 85 from its save). All three reached the same paths and exited with 0:

- `RtlAllocateHeap`: an exact-size small list, the bitmap search, list 0, extending the heap (pages committed in a segment, and a new segment), a one-unit remainder absorbed, a split that is the segment's last block or is followed by a busy block, and a virtual block above the 0xFF00-unit threshold;
- `RtlFreeHeap`: a small list, list 0, decommitting a large free run, and a virtual block; coalescing with the block before and the block after;
- committing and decommitting pages, through `find_and_commit_pages` and `decommit_free_block`;
- `_msize` and `_calloc_crt`; `VirtualAlloc` and `VirtualFree`.

These paths were never reached in those runs. They rely on their unit tests:

| Path | Unit test |
|---|---|
| `RtlReAllocateHeap` (0x0014A12E), every path, and `_realloc` (0x0017E64C) with a block | `test_heap_realloc.cpp`, `test_crt_malloc.cpp` |
| `grow_block_in_place` (0x00148A3C) | `test_heap_segments.cpp` |
| `RtlAllocateHeap` merging a split's remainder with the free block after it, and re-splitting past 0xFF00 units | `test_heap_core.cpp` |
| `insert_free_block` (0x00148897) splitting a run past 0xFF00 units | `test_heap_blocks.cpp`, and the two tests above |
| `RtlFreeHeap`'s branch for a run past 0xFF00 units, which only calls `insert_free_block`: coalescing never merges past 0xFF00, so only a lone block of 0xFF01 units under the decommit thresholds would take it | none of its own |
| `take_uncommitted_range` (0x00148261) making more records: the process heap's eight are enough | `test_heap_blocks.cpp` |
