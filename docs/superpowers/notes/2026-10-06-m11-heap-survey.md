# M11 survey: the XAPI heap and the allocator chain above it

Program: `/JSRF.XBOX` (`default.xbe`, NTSC-U, XDK 4134). Read-only survey: nothing in the repository or in Ghidra was changed.
Method: the XBE bytes were disassembled with capstone (every function listed below, in full); call sites come from a raw E8/E9 rel32 scan of every code section
(`.text`, `D3D`, `DSOUND`, `MMATRIX`, `XGRPH`, `XPP`) plus a scan of every section for 32-bit words equal to each entry address (function pointers, vtables); kernel
imports come from `symbols/kernel_imports.csv`. Cross-checks with the Ghidra MCP: `decompile_function` 0x001497DC (allocator; agrees with the disassembly line by
line), 0x00174CB0, 0x00178C40, 0x00173440, 0x00175F60 (game allocators), `get_function_callers` 0x001497DC / 0x001493B8 / 0x0014A805.
Static only: no run of `jsrf.exe` was made, so "live" below means "reachable by the callers found", not "observed".
Confidence tags: **H** = read directly from instructions, **M** = inferred from the code plus the NT5.1 heap it is a build of, **L** = guess.

---

## Summary

**What it is.** The "Rtl-style heap" statically linked into XAPILIB is the **Windows NT 5.1 (XP) `RtlHeap`** (RtlCreateHeap / RtlAllocateHeap / RtlFreeHeap /
RtlReAllocateHeap / RtlSizeHeap / RtlDestroyHeap and the `Rtlp*` helpers), built with a **16-byte `HEAP_ENTRY`** (8 bytes of header fields + 8 bytes of padding, 16-byte
granularity) instead of 8 bytes, with every debug feature stripped (no tail/free checking, no validation, no lookaside or front-end heap, no heap tags in use). Every
field of `HEAP` and `HEAP_SEGMENT` sits at the XP offset **+8** (the offsets are H, read from ~40 field accesses; the XP correspondence is M, from memory of the NT5.1 structures). One heap exists: the process heap, made by `XapiInitProcess`
(0x0014AE08) with `Flags = HEAP_GROWABLE (2)`, reserve 0x100000 / commit 0x1000 (the XBE header's heap sizes, 0x10134 / 0x10138), serialized (embedded critical
section), stored in `[0x0027DCD4]`. Everything else is a thin layer: `GetProcessHeap`, `HeapFree`, `HeapDestroy`, `LocalAlloc/GlobalAlloc`, `LocalFree/GlobalFree`, and the
CRT's `_malloc` / `_free` / `_realloc` / `_msize` / `_calloc_crt`. XAPI also has `VirtualAlloc` / `VirtualFree` / `VirtualProtect` (thin Nt* wrappers). There is **no**
`HeapCreate` caller, `HeapLock`, `HeapWalk`, `HeapValidate`, `LocalReAlloc` or `GlobalSize` anywhere in the image.

**Size of the chain.** 43 functions, **10,475 bytes**:
- 26 XAPI heap functions, 0x00148261-0x0014A878, **9,746 bytes** (the Rtl block plus the HeapFree/GetProcessHeap/LocalAlloc/LocalFree wrappers; 6 of the 26 are still
  origin `game` in `functions.csv`: 0x148381, 0x148897, 0x148991, 0x14A821, 0x14A83E, 0x14A85B);
- `VirtualAlloc` 0x00145A2F (46) and `VirtualFree` 0x00145A5D (60): 106 bytes;
- the bit-scan helper 0x0014B6C0 (4 bytes, `bsf eax,ecx; ret`, below the 5-byte patch minimum);
- 10 CRT functions (599 bytes): `_heap_alloc` 0x17C900, `__nh_malloc` 0x17C927, `_malloc` 0x17C953, `_free` 0x17C965 (+ unlock stub 0x17C9B4), `_realloc` 0x17E64C (+ stub
  0x17E6F3), `_msize` 0x17E807 (+ stub 0x17E857), `_calloc_crt` 0x180D39;
- 4 five-byte jump thunks (20 bytes): 0x4A8F0 -> `_malloc`, 0x4A900 -> `_free`, 0x17D71B -> 0x4A8F0 (operator new), 0x17D716 -> 0x4A900 (operator delete).
Shared helpers the chain calls that are not part of it: `__SEH_prolog` 0x17D1F8 / `__SEH_epilog` 0x17D231, `memmove` 0x17CEC0 (821 bytes), `__callnewh` 0x17F1BC,
`SetLastError` 0x146429, `XapiSetLastNTError` 0x146457, and (dead branches only) `_lock` 0x17F2A3 / `_unlock` 0x17F215.

**Call graph (game entries down to the kernel imports).**
```
game malloc  (960 sites, 417 fn rows) -> thunk 0x4A8F0 -> _malloc 0x17C953 -> __nh_malloc 0x17C927 -> _heap_alloc 0x17C900 -+
game free    (1410 sites, 523 rows)   -> thunk 0x4A900 -> _free 0x17C965 -> HeapFree 0x14A821 ---------------------------+   |
game HeapAlloc direct (9 fns), LocalAlloc (14 fns) -> 0x14A83E ----------------------------------------------------------+---+-> RtlAllocateHeap 0x1497DC
game HeapFree direct (11), LocalFree (16) -> 0x14A85B ---------------------------------------------------------------------> RtlFreeHeap     0x149F5E
CRT _calloc_crt 0x180D39 (HEAP_ZERO_MEMORY) ------------------------------------------------------------------------------> RtlAllocateHeap
CRT __onexit_lk -> _realloc 0x17E64C -> RtlReAllocateHeap 0x14A12E ;  _msize 0x17E807 -> RtlSizeHeap 0x148E3A (no lock)
game HeapDestroy (1 site, 0x1436D0, gated, see 7) -> 0x14A805 -> RtlDestroyHeap 0x1489AD
XapiInitProcess 0x14AE08 -> RtlCreateHeap 0x1493B8 (the only caller)

RtlAllocateHeap -> RtlpExtendHeap 0x148F87 -> RtlpFindAndCommitPages 0x148435 / RtlpInitializeHeapSegment 0x148E69 -> RtlpInsertUnCommittedPages 0x1483A2
                -> RtlpCreateUnCommittedRange 0x148261 ; RtlpInsertFreeBlock 0x148897 ; bsf 0x14B6C0
RtlFreeHeap     -> RtlpCoalesceFreeBlocks 0x1485F2 -> RtlpInsertFreeBlock / RtlpDeCommitFreeBlock 0x14910E
RtlReAllocateHeap -> RtlpGrowBlockInPlace 0x148A3C -> (0x148435, 0x1485F2, 0x148897) ; RtlAllocateHeap ; RtlFreeHeap ; RtlpGetExtraStuffPointer 0x148991
kernel imports used: NtAllocateVirtualMemory (slot 10, 0x1C3F88), NtFreeVirtualMemory (11, 0x1C3F8C), RtlEnterCriticalSection (65, 0x1C4064),
  RtlLeaveCriticalSection (64, 0x1C4060), RtlInitializeCriticalSection (77, 0x1C4094, create only), RtlRaiseException (72, 0x1C4080, dead for these callers),
  RtlCompareMemoryUlong (76, 0x1C4090, dead), NtQueryVirtualMemory (13, 0x1C3F94, create's dead HeapBase != 0 branch only), RtlNtStatusToDosError (0x1C3FD4, VirtualAlloc/Free failure)
```

**Structures** (details in section 4): `HEAP` header 0x590 bytes (+ 8 x 16-byte uncommitted-range records at +0x590, + the 0x1C-byte critical section at +0x610, segment 0 at
+0x630, first block at +0x680); `HEAP_SEGMENT` 0x44 bytes (first block at +0x50); 16-byte block header `{u16 Size(units of 16), u16 PreviousSize, u8 SegmentIndex, u8 Flags,
u8 UnusedBytes, u8 SmallTagIndex}` + 8 padding bytes (user pointer = block + 0x10; for a free block the `LIST_ENTRY` is at +8); 128 free lists `Heap+0x180 + 8*i` with a 128-bit
in-use bitmap at `Heap+0x160`; large blocks (user size >= 0xFEFF1) are separate `NtAllocateVirtualMemory` regions with a 0x30-byte prefix on the `Heap+0x58` list.

**Subtleties a bit-exact decomp must keep** (details in section 9):
1. The lockstep `heap` hash covers every committed page of every `NtAllocateVirtualMemory` reservation, i.e. the **whole heap including every metadata and stale byte**
   (free-list links left in the +8..+0xF of allocated headers, `UnusedBytes`, the critical-section words), and `game_globals` covers 0x27DCD4. Differential testing is by
   hash log, so the replacement must reproduce the heap byte for byte, including the order of list insertions and removals.
2. Free lists below 128 units are LIFO (insert at the tail, take from the tail); list 0 (>= 128 units) is sorted ascending and a new block goes **before** the first block of
   equal or larger size; allocation takes the first block >= the request from the small end.
3. Size arithmetic: `AllocationSize = (Size + 0x1F) & ~0xF`, `AllocationIndex = (Size + 0x1F) >> 4`, `UnusedBytes = AllocationSize - Size` (a 1-unit split remainder is absorbed
   into the block and adds 0x10), `RtlSizeHeap = Size*16 - UnusedBytes`. The CRT rounds every malloc request up to 16 first (`__active_heap` is a constant 0 at run time).
4. `HEAP_ZERO_MEMORY` zeroes exactly `Size` bytes after the lock is released; a large block is committed with `MEM_NOZERO` (0x800000) unless the flag is set; no zeroing pass for it.
5. Segment growth: new segment reserve = max(request + 0x1000, `Heap->SegmentReserve`), then `SegmentReserve += reserved`; commit = max(request + 0x1000, `SegmentCommit` 0x2000);
   page-granular commit inside a segment; decommit only for a free block >= 0x100 units while total free + block >= 0x1000 units.
6. The heap lock is a real kernel `RTL_CRITICAL_SECTION` in guest memory (the allocator takes it on every call unless `HEAP_NO_SERIALIZE`); `_msize` / `RtlSizeHeap` and
   `RtlDestroyHeap` do not take it.
7. Dead paths in this binary (section 8): user heap base / commit routine / user lock, `HEAP_GENERATE_EXCEPTIONS`, tail/free checking (`RtlCompareMemoryUlong`),
   tagging, `__active_heap == 3`, `_newmode != 0`, `HEAP_REALLOC_IN_PLACE_ONLY`. `realloc`/`_msize` are reached only by the CRT's atexit table (`__onexit_lk`).
8. Some game heap callers lie in code Ghidra has no function for (0x16B8D0, 0x1734B0, 0x1766D0), and 403 of the 1410 game `free` sites are `operator delete` calls in one
   blob of C++ unwind funclets (0x186B80).

---

## 1. Inventory

Origin = `origin` column of `symbols/functions.csv`; conv = convention read from the instruction stream (callee-pops `ret n` = stdcall). "redirect" = `symbols/xdk.csv`.
Proposed names are the NT5.1 `ntdll` names the code corresponds to (M-H confidence); the XDK's real names are unknown, so per spec 12.1 the Ghidra names stay `xapi__FUN_...` and
the names below are for the C++.

### 1.1 XAPILIB heap block (26 functions, 9,746 bytes)

| Address | Size | Origin / redirect | Proposed name | Conv | Role in plain words | Calls (kernel imports in bold) | In-range callers | Game callers |
|---|---|---|---|---|---|---|---|---|
| 0x00148261 | 288 | xdk / no | RtlpCreateUnCommittedRange | stdcall(Segment) ret 4 | Pops a 16-byte uncommitted-range record from `Heap+0x4C`; if none, extends the UCR-segment list `Heap+0x48` (commit 4 KB more of the 64 KB reserve, or reserve 0x10000 + commit 0x1000 a new one) and threads the new records | **NtAllocateVirtualMemory**, **NtFreeVirtualMemory** | 0x1483A2, 0x14910E | none |
| 0x00148381 | 33 | game / (no row) | RtlpDestroyUnCommittedRange | stdcall(Segment, Range) ret 8 | Pushes a record back on `Heap+0x4C`, zeroing its Address and Size | none | 0x1483A2, 0x148435, 0x14910E | none |
| 0x001483A2 | 147 | xdk / no | RtlpInsertUnCommittedPages | stdcall(Segment, Addr, Size) ret 0xC | Adds [Addr, Addr+Size) to the segment's address-sorted uncommitted-range list, merging with the neighbour on either side; maintains `NumberOfUnCommittedRanges` (+0x34) and `LargestUnCommittedRange` (+0x1C) | 0x148261, 0x148381 | 0x148E69, 0x14910E | none |
| 0x00148435 | 395 | xdk / no | RtlpFindAndCommitPages | stdcall(Heap, Seg, size_t* Size, Addr) ret 0x10 | First uncommitted range with Size >= *Size (and Address == Addr when given): commits it (`Heap->CommitRoutine` if set, else **NtAllocateVirtualMemory(MEM_COMMIT, PAGE_READWRITE)**), shrinks/removes the range, fixes the last entry's flags, returns the new block header | **NtAllocateVirtualMemory**; 0x148381 | 0x148A3C, 0x148F87 | none |
| 0x001485C0 | 50 | xdk / no | RtlpDestroyHeapSegment | stdcall(Segment) ret 4 | If the segment is not user-allocated (`Flags & 1`), releases `Segment->BaseAddress` (MEM_RELEASE, size 0) | **NtFreeVirtualMemory** | 0x1489AD | none |
| 0x001485F2 | 677 | xdk / no | RtlpCoalesceFreeBlocks | stdcall(Heap, Block, size_t* FreeSize, u8 RemoveFromList) ret 0x10 | Merges a free block with a free predecessor, then a free successor (each only if the sum <= 0xFF00 units); fixes sizes, `PreviousSize`, `LastEntryInSegment`, `TotalFreeSize`, free lists and bitmap | **RtlCompareMemoryUlong** (FILL_PATTERN blocks only, dead) | 0x148A3C, 0x148F87, 0x149F5E | none |
| 0x00148897 | 250 | game / (no row) | RtlpInsertFreeBlock | stdcall(Heap, Block, Units) ret 0xC | Links a free block into `FreeLists[Size]` (tail, sets the bitmap bit if the list was empty) or, for >= 0x80 units, into list 0 sorted ascending; splits runs > 0xFF00 units into pieces (a 0xFF01 run becomes 0xFEF0 + 0x11); `TotalFreeSize += Units` | none | 0x148A3C, 0x148E69, 0x148F87, 0x14910E, 0x1497DC, 0x149F5E, 0x14A12E | none |
| 0x00148991 | 28 | game / (no row) | RtlpGetExtraStuffPointer | stdcall(Entry) ret 4 | Address of the 16-byte "extra" area: `Entry-0x18` for a virtual block, else `Entry + Size*16 - 0x10` | none | 0x14A12E | none |
| 0x001489AD | 143 | xdk / no | RtlDestroyHeap | stdcall(Heap) ret 4 | Releases every virtual block (`Heap+0x58` list), clears `LockVariable` unless NO_SERIALIZE, releases the UCR segments (`Heap+0x48`), then the 64 segments from index 63 down to 0 (segment 0 holds the heap itself). Always returns 0. No lock, no signature check, the lock object is not deleted | **NtFreeVirtualMemory**; 0x1485C0 | 0x14A805 | none |
| 0x00148A3C | 1022 | xdk / no | RtlpGrowBlockInPlace | stdcall(Heap, Flags, Block, Size, Index) ret 0x14 | Tries to enlarge a busy block without moving it: from the following free block, or (last block) by committing more of the segment's uncommitted range; returns TRUE/FALSE. Fails if `Index > Heap->VirtualMemoryThreshold`. Absorbs a leftover of <= 2 units; zero-fills the growth when HEAP_ZERO_MEMORY; or's the settable user flags into the block | **RtlCompareMemoryUlong** (dead); 0x148435, 0x1485F2, 0x148897 | 0x14A12E | none |
| 0x00148E3A | 47 | xdk / **yes** | RtlSizeHeap | stdcall(Heap, Flags, Ptr) ret 0xC | 0xFFFFFFFF if the busy bit is clear; virtual block: `CommitSize(p-0x18) - Size(p-0x10)`; else `Size*16 - UnusedBytes(p-0x0A)`. Leaf, no lock | none | none (CRT 0x17E807) | none |
| 0x00148E69 | 286 | xdk / no | RtlpInitializeHeapSegment | stdcall(Heap, Seg, Index, Flags, Base, Uncommitted, CommitLimit) ret 0x1C | Fills a `HEAP_SEGMENT` (signature 0xFFEEFFEE), commits enough of the first page for the header and first entry, registers the uncommitted tail, sets `Heap->Segments[Index]`, and inserts the rest of the committed area as one free block flagged LAST | **NtAllocateVirtualMemory** (only when the first entry does not fit in the already-committed part; not the case for the process heap); 0x1483A2, 0x148897 | 0x148F87, 0x1493B8 | none |
| 0x00148F87 | 391 | xdk / no | RtlpExtendHeap | stdcall(Heap, Size) ret 8 | Called when no free block fits: tries to commit pages in an existing segment (`NumberOfUnCommittedPages` and `LargestUnCommittedRange` large enough); else, if `Heap->Flags & GROWABLE`, uses the first empty segment slot to reserve (max(Size+0x1000, SegmentReserve), halving on failure) and commit (max(Size+0x1000, SegmentCommit)) a new segment | **NtAllocateVirtualMemory**, **NtFreeVirtualMemory** (rollback); 0x148435, 0x1485F2, 0x148897, 0x148E69 | 0x1497DC | none |
| 0x0014910E | 682 | xdk / no | RtlpDeCommitFreeBlock | stdcall(Heap, Block, Units) ret 0xC | Decommits (MEM_DECOMMIT 0x4000) the whole pages inside a big free block, keeping head and tail fragments as free blocks (a 1-unit fragment is avoided by moving one page); without decommit (`CommitRoutine != 0`) only re-inserts | **NtFreeVirtualMemory**; 0x148261, 0x148381, 0x1483A2, 0x148897 | 0x149F5E | none |
| 0x001493B8 | 1060 | xdk / no | RtlCreateHeap | stdcall(Flags, HeapBase, Reserve, Commit, Lock, Params) ret 0x18 | Builds a heap (section 5.1). SEH `__try` around the parameter copy | **NtAllocateVirtualMemory**, **NtFreeVirtualMemory**, **NtQueryVirtualMemory** (dead branch), **RtlInitializeCriticalSection**; 0x148E69, memmove 0x17CEC0 | none | none (XapiInitProcess 0x14AE08) |
| 0x001497DC | 1900 | xdk / **yes** | RtlAllocateHeap | stdcall(Heap, Flags, Size) ret 0xC | The allocator (section 5.2). SEH `__try/__finally` (finally = unlock stub 0x149F4B) | **RtlEnterCriticalSection**, **RtlLeaveCriticalSection**, **NtAllocateVirtualMemory**, **RtlRaiseException** (dead); 0x148897, 0x148F87, 0x14B6C0 | 0x14A12E, 0x14A83E | 9 fns (+3 undefined), see 6.1 |
| 0x00149F4B | 19 | xdk / no | (finally stub of RtlAllocateHeap) | funclet, uses caller frame | `if (locked) RtlLeaveCriticalSection(Heap->LockVariable)` | **RtlLeaveCriticalSection** | 0x1497DC | none |
| 0x00149F5E | 442 | xdk / **yes** | RtlFreeHeap | stdcall(Heap, Flags, Ptr) ret 0xC, returns BOOLEAN in AL | The free (section 5.3). NULL -> TRUE. SEH `__try/__finally` (finally = 0x14A11B) | **RtlEnterCriticalSection**, **RtlLeaveCriticalSection**, **NtFreeVirtualMemory**; 0x1485F2, 0x148897, 0x14910E | 0x14A12E, 0x14A821, 0x14A85B | none |
| 0x0014A11B | 19 | xdk / no | (finally stub of RtlFreeHeap) | funclet | same as 0x149F4B | **RtlLeaveCriticalSection** | 0x149F5E | none |
| 0x0014A12E | 1729 | xdk / **yes** | RtlReAllocateHeap | stdcall(Heap, Flags, Ptr, Size) ret 0x10 | Realloc (section 5.4). Two-level SEH: `__finally` (unlock, 0x14A7EF) around an `__except(code != STATUS_NO_MEMORY)` that swallows every other exception and returns NULL | **RtlEnterCriticalSection**, **RtlLeaveCriticalSection**, **NtFreeVirtualMemory**, **RtlRaiseException**, **RtlCompareMemoryUlong** (dead); 0x148897, 0x148991, 0x148A3C, 0x1497DC, 0x149F5E, memmove 0x17CEC0 | none | none (CRT `_realloc`) |
| 0x0014A7EF | 22 | xdk / no | (finally stub of RtlReAllocateHeap) | funclet | `if (locked) Leave([[ebp-0x1C]+0x580])` | **RtlLeaveCriticalSection** | 0x14A12E | none |
| 0x0014A805 | 28 | xdk / **yes** | HeapDestroy | stdcall(Heap) ret 4 | `if (RtlDestroyHeap(h) == 0) return TRUE; SetLastError(6); return FALSE` | 0x1489AD, SetLastError 0x146429 | none | 1 (0x1436D0), gated |
| 0x0014A821 | 23 | game / (no row) | HeapFree | stdcall(Heap, Flags, Ptr) ret 0xC | `movzx eax, RtlFreeHeap(...)` (BOOL) | 0x149F5E | 0x17C965 | 11 sites |
| 0x0014A838 | 6 | xdk / **yes** | GetProcessHeap | no args | `mov eax,[0x27DCD4]; ret` | none | 0x17C900, 0x17C965, 0x17E64C (x2), 0x17E807, 0x180D39 | 19 sites / 15 fns |
| 0x0014A83E | 29 | game / (no row) | LocalAlloc (= GlobalAlloc) | stdcall(uFlags, Size) ret 8 | `RtlAllocateHeap([0x27DCD4], (uFlags >> 3) & 8, Size)`: LMEM_ZEROINIT 0x40 -> HEAP_ZERO_MEMORY 8; no handle/moveable support | 0x1497DC | 0x146B52, 0x14AF17 | 14 sites |
| 0x0014A85B | 30 | game / (no row) | LocalFree (= GlobalFree) | stdcall(Ptr) ret 4 | `RtlFreeHeap([0x27DCD4], 0, Ptr)`; returns 0 on success, Ptr on failure (`neg al; sbb eax,eax; not eax; and eax,ptr`) | 0x149F5E | 0x146BE7, 0x14AF17 (x2) | 16 sites |

### 1.2 XAPI virtual-memory wrappers and the helper

| Address | Size | Origin / redirect | Name | Conv | Behaviour | Callers |
|---|---|---|---|---|---|---|
| 0x00145A2F | 46 | xdk / **yes** | VirtualAlloc | stdcall(lpAddress, dwSize, flAllocationType, flProtect) ret 0x10 | `st = NtAllocateVirtualMemory(&lpAddress, 0, &dwSize, type, protect)`; success -> returns the updated `lpAddress`; failure -> `XapiSetLastNTError(st)` (RtlNtStatusToDosError + SetLastError into TLS) and returns 0. No flag translation. | 22 game sites (21 in `.text`, 1 in MMATRIX 0x1BB690): every one passes type **0x3000** and protect **4**, address 0 (two pass a register that is 0) |
| 0x00145A5D | 60 | xdk / **yes** | VirtualFree | stdcall(lpAddress, dwSize, dwFreeType) ret 0xC | If `(dwFreeType & 0x8000)` and `dwSize != 0`: `XapiSetLastNTError(0xC000000D)` and return 0 (the XDK rule); else `NtFreeVirtualMemory(&lpAddress, &dwSize, type)`; returns 1 on success, else sets the last error and returns 0 | 112 sites (111 `.text`, 1 MMATRIX 0x1BB720): all pass **0x8000 (MEM_RELEASE) with size 0** |
| 0x00145A99 | 44 | xdk / yes | VirtualProtect | stdcall(4 args) ret 0x10 | NtProtectVirtualMemory wrapper | 7 game sites (not an allocator; listed for completeness) |
| 0x0014B6C0 | 4 | game / (no row) | (bit scan) | custom: ECX in, AL out | `bsf eax, ecx; ret`; callers use `movsx eax, al` | 0x1497DC (+0x177), XAPI 0x14AF17 (+0x7D) |

No other XAPI memory wrapper exists: there is no HeapCreate (0x1493B8 has a single caller), no HeapSize/HeapReAlloc/GlobalSize wrapper (the CRT calls the Rtl functions directly), no
`VirtualQuery` (NtQueryVirtualMemory is called only inside RtlCreateHeap), no `XPhysicalAlloc` wrapper in the heap block (physical memory is `MmAllocateContiguousMemory[Ex]` called by
D3D/XAPI code; D3D's own pool uses `ExAllocatePoolWithTag`).

### 1.3 CRT front end (10 functions + 4 thunks, 619 bytes)

| Address | Size | Origin / row name | C name | Conv | Behaviour (with the runtime values of the CRT globals) |
|---|---|---|---|---|---|
| 0x0004A8F0 | 5 | crt `_malloc` | (thunk) | `jmp 0x17C953` | the game's `malloc` |
| 0x0004A900 | 5 | game `thunk_FUN_0017c965` | (thunk) | `jmp 0x17C965` | the game's `free` |
| 0x0017D71B | 5 | crt `_malloc` | operator new (thunk) | `jmp 0x4A8F0` | 1 game caller (0x1681A8, FUN_00168130) |
| 0x0017D716 | 5 | game | operator delete (thunk) | `jmp 0x4A900` | 2 callers: game 0x1681E1 (same function), XGRAPHC XGCompressRect (+0x8E0) |
| 0x0017C900 | 39 | game `FUN_0017c900` | `_heap_alloc` | cdecl(size) | `if (size == 0) size = 1; if (__active_heap[0x27E060] != 1) size = (size + 15) & ~15; return RtlAllocateHeap(GetProcessHeap(), 0, size);` (`__active_heap` is never written: 0, so the round-up always happens) |
| 0x0017C927 | 44 | crt `__nh_malloc` | `_nh_malloc(size, nhFlag)` | cdecl | `if (size > 0xFFFFFFE0) return NULL; loop { p = _heap_alloc(size); if (p || nhFlag == 0) return p; if (!__callnewh(size)) return NULL; }` |
| 0x0017C953 | 18 | crt `_malloc` | `malloc(size)` | cdecl | `return _nh_malloc(size, _newmode[0x265204])` (`_newmode` is 0, so no new-handler retry) |
| 0x0017C965 | 77 | game `FUN_0017c965` | `free(p)` | cdecl, SEH (scope 0x1E4258) | `if (p) { if (__active_heap == 3) { _lock(4); /* sbh body removed */ _unlock(4); } HeapFree(GetProcessHeap(), 0, p); }` with `__active_heap` = 0 it is just `HeapFree` |
| 0x0017C9B4 | 9 | game | (finally stub of free) | | `_unlock(4)` |
| 0x0017E64C | 237 | game `FUN_0017e64c` | `realloc(p, size)` | cdecl, SEH | `p == NULL -> malloc(size)`; `size == 0 -> free(p), return NULL`; otherwise `size > 0xFFFFFFE0 -> NULL` else `RtlReAllocateHeap(GetProcessHeap(), 0, p, size)` (no 16-rounding: that is only in the `__active_heap == 3` branch); on NULL with `_newmode == 0` return NULL |
| 0x0017E6F3 | 9 | game | (finally stub) | | `_unlock(4)` |
| 0x0017E807 | 80 | game `FUN_0017e807` | `_msize(p)` | cdecl, SEH | `RtlSizeHeap(GetProcessHeap(), 0, p)` (the `== 3` branch dead) |
| 0x0017E857 | 9 | game | (finally stub) | | `_unlock(4)` |
| 0x00180D39 | 77 | game `FUN_00180d39` | `_calloc_crt(n, size)` | cdecl | `size = n*size` (no overflow check; 0 -> 1); `> 0xFFFFFFE0` -> NULL; `RtlAllocateHeap(GetProcessHeap(), HEAP_ZERO_MEMORY, size)`; callbacks as `_nh_malloc` with `_newmode` |

---

## 2. Global state read or written by the chain

| Address | What | Value at run time | Evidence |
|---|---|---|---|
| 0x0027DCD4 | process heap handle (`GetProcessHeap`) | written once by XapiInitProcess at 0x14AE45 | only 4 code references: 0x14A839, 0x14A84F, 0x14A863, 0x14AE46. Inside `game_globals` (0x1EB760-0x27E074), so it is hashed |
| 0x0027DCD8 (bytes +1, +2) | NtGlobalFlag-shaped word: `[0x27DCDA] & 0x20` (0x200000, disable heap coalescing) and `[0x27DCD9] & 8` (0x800, heap tagging) | **0** (BSS, no writer) | read only by RtlCreateHeap (0x14941B, 0x149686); `Flags \|= 0x80` and the tag area are therefore never produced |
| 0x0027DCDC | top-level unhandled-exception filter | 0 | not heap |
| 0x0022DFD4 / D8 / DC / E0 | default heap parameters: SegmentReserve **0x100000**, SegmentCommit **0x2000**, DeCommitTotalFreeThreshold **0x10000**, DeCommitFreeBlockThreshold **0x1000** | initialised `.data` (read from the XBE) | read by RtlCreateHeap 0x14942D/0x149439/0x149447/0x149454 |
| 0x00010134 / 0x00010138 | XBE header "PE heap reserve" / "PE heap commit" | **0x100000 / 0x1000** (JSRF's default.xbe) | passed by XapiInitProcess |
| 0x0027E060 | CRT `__active_heap` | **0** (BSS, no writer) | compared with 1 and 3 at 0x17C909, 0x17C978, 0x17E682, 0x17E813, 0x180D4F |
| 0x00265204 | CRT `_newmode` | **0** (BSS, no writer) | pushed by `_malloc`, tested by `_realloc`, `_calloc_crt` |
| 0x00265200 | CRT new-handler pointer (`__callnewh`) | 0 | dead |
| 0x0027E064 / 0x0027E068 | `__onexit` table end / begin | set by `___onexitinit` and `__onexit_lk` | the only users of `realloc` and `_msize` |
| 0x00264850 | XAPI TLS slot index (`SetLastError` stores the last error at `[TLS[idx]+4]`) | | touched on VirtualAlloc/VirtualFree/HeapDestroy failure only |
| fs:[0] | SEH chain, pushed by `__SEH_prolog` 0x17D1F8 | | stack only |

---

## 3. Calling-convention facts for the replacement bindings

- All of the Rtl block and its wrappers are **stdcall** (callee pops); `xdk.csv` still says `unknown` for them, so each needs its convention set in Ghidra and a re-export before it
  can be registered (AGENTS rule: the host refuses a registered function whose `xdk.csv` convention differs). The CRT functions are cdecl. The thunks are plain `jmp`.
- 0x149F5E returns a **BOOLEAN in AL only** (`mov al,[ebp-0x1e]` at the end, `mov al,1` for the NULL-pointer path); the wrapper 0x14A821 does `movzx eax, al`, 0x14A85B tests `al`
  (`neg al`), and 0x17C965 ignores the result, so the upper EAX bits are never read.
- 0x148E3A takes the **pointer as its third argument** (`[esp+0xC]`); the first two are never read.
- 0x14B6C0 is a register convention (ECX in, AL out), too short (4 bytes) to carry a 5-byte patch, so it stays native or is inlined into 0x1497DC.
- 0x1497DC / 0x149F5E / 0x14A12E / 0x1493B8 run a `__SEH_prolog`, so they carry a standard x86 SEH frame and an `EH_epilog`; none of that is guest-visible once the function has returned (stack only).
- Return values: 0x1497DC / 0x14A12E return the pointer in EAX (0 on failure), 0x1493B8 the heap pointer or 0, 0x1489AD always 0.
- `symbols/xdk.csv` rows with `redirect=yes` in the chain: 0x145A2F, 0x145A5D, 0x148E3A, 0x1497DC, 0x149F5E, 0x14A12E, 0x14A805, 0x14A838 (and 0x145A99). Rows with `redirect=no`: the other internals.
  Nothing in the chain is replaced today: all of it runs natively.

---

## 4. Data structures (all offsets verified against instructions unless marked)

### 4.1 `HEAP` (the process heap's first allocation; segment 0 starts inside it)

Layout = the XP `HEAP` with every field at or after `Signature` shifted by +8. "XP" is the offset in Windows XP SP2's `HEAP` for orientation (M).

| Off | XP | Size | Field | Written / read by | Conf |
|---|---|---|---|---|---|
| +0x00 | 0x00 | 16 | `Entry` (a `HEAP_ENTRY`): `Size` u16 = (header bytes up to segment 0)/16 = **0x63**, `Flags` (+5) = 1 (BUSY) | create 0x1496BE, 0x1496C4 | H |
| +0x10 | 0x08 | 4 | `Signature` = 0xEEFFEEFF | create 0x1496CB (never checked) | H |
| +0x14 | 0x0C | 4 | `Flags` (create arg: 2, | 0x80 if [0x27DCDA]&0x20, | 0x80000000 if user lock). Tests: `& 1` NO_SERIALIZE (destroy), `& 2` GROWABLE (alloc 0x149E13, extend 0x149001) | create 0x1496D8 | H |
| +0x18 | 0x10 | 4 | `ForceFlags` = `Flags & 0x6001007D`; or'd into every call's flags | create 0x1496E3; alloc/free/realloc | H |
| +0x1C | 0x14 | 4 | `VirtualMemoryThreshold` in 16-byte units = `(param + 0xF) >> 4` = **0xFF00** | create 0x1497AE; alloc 0x1499AA, grow 0x148A49 | H |
| +0x20 | 0x18 | 4 | `SegmentReserve` bytes = 0x100000; **grows by every new segment's reserve** (0x149074) | create, extend | H |
| +0x24 | 0x1C | 4 | `SegmentCommit` = 0x2000 | create, extend 0x14907A | H |
| +0x28 | 0x20 | 4 | `DeCommitFreeBlockThreshold` in units = `[0x22DFE0] >> 4` = **0x100** | create, free 0x14A03A | H |
| +0x2C | 0x24 | 4 | `DeCommitTotalFreeThreshold` in units = `[0x22DFDC] >> 4` = **0x1000** | create, free 0x14A044 | H |
| +0x30 | 0x28 | 4 | `TotalFreeSize` in units (sum of all free blocks) | everywhere | H |
| +0x34 | 0x2C | 4 | `MaximumAllocationSize` = 0x7FFDEFFF (not tested by any code) | create | H |
| +0x38 | 0x30 | 2 | `ProcessHeapsListIndex` = 0 | create 0x14976A | M |
| +0x3A | 0x32 | 2 | `HeaderValidateLength` = distance from the heap to the lock = **0x610** | create 0x1496F9 (never used) | M |
| +0x3C | 0x34 | 4 | `HeaderValidateCopy` = 0 | create | M |
| +0x40..+0x47 | 0x38..0x3F | 8 | `NextAvailableTagIndex`, `MaximumTagIndex`, `TagEntries`: untouched (0) | | L |
| +0x48 | 0x40 | 4 | `UCRSegments` (singly linked list of `HEAP_UCR_SEGMENT`) | 0x148261, destroy | H |
| +0x4C | 0x44 | 4 | `UnusedUnCommittedRanges` (singly linked list head of free 16-byte records) | create chain of 8 at +0x590; 0x148261, 0x148381 | H |
| +0x50 | 0x48 | 4 | `AlignRound` = **0x1F** (16 header + 15) | create 0x1497C0; realloc 0x14A16B | H |
| +0x54 | 0x4C | 4 | `AlignMask` = **0xFFFFFFF0** | create 0x1497CA; realloc 0x14A170 | H |
| +0x58 | 0x50 | 8 | `VirtualAllocdBlocks` `LIST_ENTRY` (Flink +0x58, Blink +0x5C; self-linked when empty) | create 0x14971A-0x149726; alloc 0x149E9D; free 0x14A0B6 | H |
| +0x60 | 0x58 | 256 | `Segments[64]` pointers (index = `SegmentIndex` byte of a block) | 0x148E69 stores; alloc/free read `[Heap+idx*4+0x60]` | H |
| +0x160 | 0x158 | 16 | `FreeListsInUseBitmap`: 4 dwords, bit i = `FreeLists[i]` non-empty (i = 1..127; accessed as bytes `[Heap + 0x160 + (i>>3)]` bit `i&7`, and as dwords by the allocator's search) | alloc 0x1498C1; insert 0x148923; free 0x14A007 | H |
| +0x170 | 0x168 | 2 | `FreeListsInUseTerminate` = 0xFFFF | create 0x1496E9 | M |
| +0x172..+0x17B | | 10 | `AllocatorBackTraceIndex`, `NonDedicatedListLength`, `LargeBlocksIndex`: untouched (0) | | L |
| +0x17C | 0x174 | 4 | `PseudoTagEntries` pointer; only non-zero when [0x27DCD9]&8; tested by realloc 0x14A17F (`cmp [heap+0x17C],0`) | create 0x149698 (dead) | H/M |
| +0x180 | 0x178 | 1024 | `FreeLists[128]`: 128 `LIST_ENTRY` (8 bytes), `FreeLists[i]` at +0x180+8*i, initially self-linked (create loop 0x14970C). **List 0 = all blocks >= 0x80 units, ascending by size** | | H |
| +0x580 | 0x578 | 4 | `LockVariable`: pointer to the `RTL_CRITICAL_SECTION` (= Heap+0x610 for the process heap); zeroed by destroy unless NO_SERIALIZE | create 0x14973D; every API | H |
| +0x584 | 0x57C | 4 | `CommitRoutine` (0 for the process heap) | create 0x1497B7; 0x148484, 0x149118 | H |
| +0x588..+0x58F | | 8 | untouched (XP `FrontEndHeap` area) | | L |
| (sizeof) | | | **0x590** without lock, 0x5AC with the embedded lock (`HeapHeaderSize` local, create 0x1494D7/0x1494EF) | | H |
| +0x590 | | 128 | 8 x `HEAP_UNCOMMMTTED_RANGE` records of 16 bytes (`Next`, `Address`, `Size`, filler), chained from `Heap+0x4C` (create loop 0x149677); chain ends with a NULL in the 8th | | H |
| +0x610 | | 0x1C | embedded `RTL_CRITICAL_SECTION` (Xbox layout: dispatcher header 0x10, `LockCount` +0x10, `RecursionCount` +0x14, `OwningThread` +0x18); `RtlInitializeCriticalSection` at 0x149734; only when `Lock == 0` was passed | | H |
| +0x630 | | | **segment 0** (`(0x5AC + 0x80 + 0xF) & ~0xF`) | | H |
| +0x680 | | | first `HEAP_ENTRY` of the heap (segment's `FirstEntry` = segment + 0x50) | | H |

With heap tagging on (dead), a 0x60C-byte tag area would sit between the ranges and the lock, and the first-block offset would grow by 0x60C.

### 4.2 `HEAP_SEGMENT` (0x44 bytes, FirstEntry at +0x50)

| Off | Field | Value / use | Conf |
|---|---|---|---|
| +0x00 | `Entry` (16 bytes): `Size` = (FirstEntry - Segment)/16 = 5, `PreviousSize` = Heap's `Entry.Size` (0x63) for segment 0, else 0; `SegmentIndex`; `Flags` = 1 | 0x148F01, 0x148F09, 0x148F27, 0x148F31 | H |
| +0x10 | `Signature` = 0xFFEEFFEE | never checked | H |
| +0x14 | `Flags` (arg): bit 0 = user-allocated (destroy does not release it); 0 for the process heap | 0x148F0F; 0x1485C7 | H |
| +0x18 | `Heap` | | H |
| +0x1C | `LargestUnCommittedRange` (bytes); 0 = "recompute", see 0x1484B8 and the loop at 0x1485A5 | 0x1483DD..; 0x148435 | H |
| +0x20 | `BaseAddress` | | H |
| +0x24 | `NumberOfPages` | | H |
| +0x28 | `FirstEntry` | | H |
| +0x2C | `LastValidEntry` = Base + pages*0x1000 | insert-free-block stops at it | H |
| +0x30 | `NumberOfUnCommittedPages` | | H |
| +0x34 | `NumberOfUnCommittedRanges` | | H |
| +0x38 | `UnCommittedRanges` (singly linked, ascending address) | | H |
| +0x3C | `AllocatorBackTraceIndex`/reserved | untouched | L |
| +0x40 | `LastEntryInSegment` | maintained at every split/merge that touches a LAST_ENTRY block | H |

### 4.3 Block header (`HEAP_ENTRY`, 16 bytes) and the user pointer

```
block + 0x00  u16  Size            in units of 16 bytes, INCLUDING the 16-byte header (max 0xFF00 per block)
block + 0x02  u16  PreviousSize    units of the physically preceding block; for a segment's first block = Segment.Entry.Size (5)
block + 0x04  u8   SegmentIndex    index into Heap->Segments[]
block + 0x05  u8   Flags           0x01 BUSY, 0x02 EXTRA_PRESENT, 0x04 FILL_PATTERN, 0x08 VIRTUAL_ALLOC, 0x10 LAST_ENTRY, 0x20/0x40/0x80 settable user flags
block + 0x06  u8   UnusedBytes     AllocationSize - requested size (0x10..0x2F); size reported = Size*16 - UnusedBytes
block + 0x07  u8   SmallTagIndex   always 0 here
block + 0x08  8 bytes              free block: LIST_ENTRY {Flink at +8, Blink at +0xC} (pointers to the LIST_ENTRY inside other free blocks, i.e. block+8)
                                   busy block: padding; whatever the free list left there stays
block + 0x10                       user data (= the pointer malloc/HeapAlloc returns; 16-byte aligned)
```
- Block addresses in a segment: segment base + 0x50 (+0x680 in the heap's own segment) + a multiple of 16, so user pointers are 16-aligned. Free-list pointers in `FreeLists[]` and in blocks point at
  `block + 8` (the code subtracts 8 to get the block).
- gap_notes' offsets map as: `p-0x10` = Size, `p-0x0B` = Flags, `p-0x0A` = UnusedBytes, `p-0x18` = `CommitSize` of a virtual block (see 4.4).
- The "extra" area (EXTRA_PRESENT): 16 bytes at the END of a normal block (`block + Size*16 - 0x10`), `{u16 AllocatorBackTraceIndex, u16 TagIndex, u32 Settable, 8 pad}`; for a virtual block at `Base+8`.
  The allocator never sets EXTRA_PRESENT on a normal block, so only virtual blocks have one (and it is all zero).

### 4.4 Virtual (large) block

Created when `AllocationIndex > Heap->VirtualMemoryThreshold (0xFF00)`, i.e. `(Size + 0x1F) >> 4 > 0xFF00` (`Size + 0x1F >= 0xFF010`), so a user size of **0xFEFF1 bytes or more**.
One `NtAllocateVirtualMemory(&0, 0, &(AllocationSize + 0x20), MEM_COMMIT [| MEM_NOZERO 0x800000 unless HEAP_ZERO_MEMORY], PAGE_READWRITE)` (no MEM_RESERVE: the kernel reserves and commits).
```
Base + 0x00  LIST_ENTRY  Flink, Blink      linked into Heap->VirtualAllocdBlocks (Heap+0x58) at the tail
Base + 0x08  16 bytes    ExtraStuff        zero (the whole first 0x30 bytes are zeroed by the allocator)
Base + 0x18  u32         CommitSize        = the region size the kernel returned (page-rounded)
Base + 0x1C  u32         ReserveSize       = same value
Base + 0x20  HEAP_ENTRY  BusyBlock         Size (u16 at +0x20) = RegionSize - requested Size (NOT units), Flags (+0x25) = 0x0B (BUSY | EXTRA_PRESENT | VIRTUAL_ALLOC)
Base + 0x30              user data
```
Free: unlink, unlock, `NtFreeVirtualMemory(&Base, &0, MEM_RELEASE)`; a failure makes `RtlFreeHeap` return FALSE. Realloc to a smaller size releases the tail with
`NtFreeVirtualMemory(&(Base+newRegion), &tail, MEM_RELEASE)` (a partial release; xkrnl decommits instead) and lowers `CommitSize`.

### 4.5 Small records

- `HEAP_UNCOMMMTTED_RANGE` (16): `+0 Next`, `+4 Address`, `+8 Size` (bytes), `+0xC` filler (H).
- `HEAP_UCR_SEGMENT` (header 0x10): `+0 Next`, `+4 ReserveSize` (0x10000), `+8 CommitSize` (grows by 0x1000), `+0xC` filler; ranges follow from `+0x10`; each new one is `Reserve 0x10000 / Commit 0x1000` (H).
- `MEMORY_BASIC_INFORMATION` as the Xbox kernel fills it: `BaseAddress +0`, `RegionSize +0xC`, `State +0x10` (0x10000 free, 0x1000 commit, 0x2000 reserve); NtQueryVirtualMemory takes 2 arguments (only RtlCreateHeap's dead branch).

---

## 5. Behaviour, function by function (pseudo-C read from the disassembly)

### 5.1 RtlCreateHeap 0x001493B8 (H)

```
RtlCreateHeap(Flags, HeapBase, ReserveSize, CommitSize, Lock, Parameters):
  params[12] = {0}                                         // RTL_HEAP_PARAMETERS, 0x30 bytes
  __try { if (Parameters && Parameters->Length == 0x30) memmove(params, Parameters, 0x30); } __except(1) { fail }   // 0x1493DF
  if ([0x27DCDA] & 0x20) Flags |= 0x80                      // dead (0)
  defaults: SegmentReserve=[0x22DFD4] SegmentCommit=[0x22DFD8] DeCommitFreeBlock=[0x22DFE0] DeCommitTotalFree=[0x22DFDC]
            MaximumAllocationSize=0x7FFDEFFF; if (VirtualMemoryThreshold==0 || > 0xFF000) VirtualMemoryThreshold = 0xFF000
  if (CommitSize == 0) { CommitSize = 0x1000; ReserveSize = ReserveSize ? roundup(ReserveSize,0x1000) : 0x40000; }
  else { CommitSize = roundup(CommitSize,0x1000); ReserveSize = ReserveSize ? roundup(ReserveSize,0x1000) : roundup(CommitSize,0x10000); }
  HeaderSize = 0x590
  if (!(Flags & 1))      { if (Lock) Flags |= 0x80000000 else { HeaderSize = 0x5AC; Lock = -1 } }   // embedded lock
  else if (Lock) fail
  if (HeapBase) { ... user-supplied memory / CommitRoutine / NtQueryVirtualMemory ... }   // dead for the game: XapiInitProcess passes 0
  else { if (params.CommitRoutine) fail;
         NtAllocateVirtualMemory(&Base, 0, &ReserveSize, MEM_RESERVE 0x2000, PAGE_READWRITE 4); fail on error;
         NtAllocateVirtualMemory(&Base, 0, &CommitSize, MEM_COMMIT 0x1000, 4);                  // on error: NtFreeVirtualMemory(&Base,&ReserveSize,MEM_RELEASE 0x8000), fail
         Uncommitted = Base + CommitSize }
  Heap = Base
  chain 8 uncommitted records at Heap+0x590 (16 bytes apart), list head Heap+0x4C; (tagging branch dead)
  Heap->Entry.Size = (HeaderSize + 0x80 + 0xF) >> 4 (0x63) ; Entry.Flags = 1 ; Signature ; Flags ; ForceFlags = Flags & 0x6001007D
  *(u16*)(Heap+0x170) = 0xFFFF ; HeaderValidateLength(+0x3A) = (Heap+0x610) - Heap ; +0x3C = 0
  for i in 0..127: FreeLists[i] = self-linked ; VirtualAllocdBlocks self-linked
  if (Lock == -1) { Lock = Heap + 0x610; RtlInitializeCriticalSection(Lock) } ; Heap->LockVariable = Lock
  RtlpInitializeHeapSegment(Heap, Heap + 0x630, 0, flagUserMemory, Heap, Uncommitted, Heap + ReserveSize)   // FALSE -> return NULL
  then ProcessHeapsListIndex = 0, SegmentReserve = params.SegmentReserve, SegmentCommit = params.SegmentCommit,
       DeCommitFreeBlockThreshold = params.DeCommitFreeBlock >> 4, DeCommitTotalFreeThreshold = params.DeCommitTotalFree >> 4,
       MaximumAllocationSize, VirtualMemoryThreshold = (params.VMT + 0xF) >> 4, CommitRoutine, AlignRound = 0x1F, AlignMask = 0xFFFFFFF0
  return Heap
```
Concrete process heap (Flags 2, Reserve 0x100000, Commit 0x1000): reservation 1 MB (64 KB aligned by the kernel arena), 4 KB committed; heap at the base; lock at +0x610,
`LockVariable` = base+0x610; segment 0 at +0x630 (its `Entry.Size` = 5, `Entry.PreviousSize` = the heap's 0x63), `FirstEntry` at +0x680 with `PreviousSize` = 5; one uncommitted
range {Base+0x1000, 0xFF000}; `NumberOfUnCommittedPages` 255; the first free block is (0x1000-0x680)/16 = **0x98 units**, flagged LAST, in `FreeLists[0]`; `TotalFreeSize` = 0x98.

`RtlpInitializeHeapSegment` 0x148E69 (H): `NumberOfPages = (CommitLimit - Base) / 0x1000` (signed idiv); `FirstEntry = (Segment + 0x57) & ~0xF`; `PreviousSize = (Heap == Base) ? Heap->Entry.Size : 0`;
if `FirstEntry + 0x10 >= Uncommitted` it commits just the missing bytes (rounded to a page) when below the commit limit, else fails; fills the segment fields; if `NumberOfUnCommittedPages`
calls `RtlpInsertUnCommittedPages(Seg, Uncommitted, pages*0x1000)`; stores `Heap->Segments[Index]`; makes `FirstEntry` a free block `{Flags 0x10, PreviousSize = Segment.Entry.Size, SegmentIndex}` of
`(Uncommitted - FirstEntry) / 16` units and calls `RtlpInsertFreeBlock`; `Segment->LastEntryInSegment = FirstEntry`.

### 5.2 RtlAllocateHeap 0x001497DC (H; the Ghidra decompile agrees)

```
Flags |= Heap->ForceFlags;  if (Size == 0) Size = 1;
AllocationSize  = (Size + 0x1F) & ~0xF;   AllocationIndex = (Size + 0x1F) >> 4;      // no overflow test: a huge Size wraps
__try {
  if (!(Flags & 1)) { RtlEnterCriticalSection(Heap->LockVariable); locked = 1; }
  if (AllocationIndex < 0x80) {
    head = &Heap->FreeLists[AllocationIndex];
    if (head not empty) {                                   // exact fit: take the TAIL (Blink - 8), no split
        B = head->Blink - 8; unlink(B); if (list now empty) bitmap ^= bit;
        Heap->TotalFreeSize -= AllocationIndex;
        B->Flags = (B->Flags & 0x10) | 1;  B->UnusedBytes = AllocationSize - Size;  B->SmallTagIndex = 0;  goto finish
    }
    // first non-empty list above: mask = bitmap[AllocationIndex>>5] & ~((1 << (AllocationIndex & 31)) - 1); then dwords k+1.. (max 4 dwords)
    // list = FreeLists[32*dword + bsf(bits)]; B = list->Blink - 8 (tail); unlink(B); clear the bit if the list became empty; goto split
    // nothing found: fall through to the large-block search
  } else if (AllocationIndex > Heap->VirtualMemoryThreshold) { virtual path (4.4); goto finish_virtual }
  // large-list path: FreeLists[0] is ascending
  L = &FreeLists[0];  last = L->Blink;
  if (last != L && Size(last-8) >= AllocationIndex) { p = L->Flink; while (Size(p-8) < AllocationIndex) p = p->Flink; B = p - 8; unlink(B) }   // no bitmap bit for list 0
  else { B = RtlpExtendHeap(Heap, AllocationSize); if (!B) { status = 0xC0000017; goto fail } ; unlink(B) }          // B was inserted into a list by extend
split:
  FreeFlags = B->Flags;  Heap->TotalFreeSize -= B->Size;
  B->Flags = 1; rem = B->Size - AllocationIndex; B->Size = AllocationIndex; B->UnusedBytes = AllocationSize - Size; B->SmallTagIndex = 0;
  if (rem == 1) { B->Size += 1; B->UnusedBytes += 0x10; }                       // a 1-unit remainder is absorbed
  else if (rem > 1) {
     S = B + AllocationIndex*16;  S->Flags = FreeFlags; S->PreviousSize = AllocationIndex; S->SegmentIndex = B->SegmentIndex; S->Size = rem;
     if (FreeFlags & 0x10) { S->Flags &= 0x10; insert S in its list (tail, or sorted for >= 0x80; set bit); TotalFreeSize += rem; FreeFlags = 0; Segment[S->SegmentIndex]->LastEntryInSegment = S }
     else { N = S + rem*16;
            if (N->Flags & 1) { N->PreviousSize = rem; S->Flags &= 0x10; insert S; TotalFreeSize += rem }
            else { S->Flags = N->Flags; unlink(N) (+bit); TotalFreeSize -= N->Size; rem += N->Size;
                   if (rem > 0xFF00) RtlpInsertFreeBlock(Heap, S, rem)       // the same function then does TotalFreeSize += rem
                   else { S->Size = rem; if (!(S->Flags & 0x10)) (S + rem*16)->PreviousSize = rem; S->Flags &= 0x10; insert S; TotalFreeSize += rem }
                   if (S->Flags & 0x10) Segment[S->SegmentIndex]->LastEntryInSegment = S ; FreeFlags = 0 } }
  }
  if (FreeFlags & 0x10) B->Flags |= 0x10;
finish:
  result = B + 0x10
} __finally { if (locked) RtlLeaveCriticalSection(Heap->LockVariable); }
if (Flags & 8) memset(result, 0, Size);            // after the unlock, exactly Size bytes, 4-byte then 1-byte stores
return result;
fail: if (Flags & 4) RtlRaiseException({Code 0xC0000017, Flags 0, Record 0, NumberParameters 1, Param[0] = AllocationSize});  // ExceptionAddress is left UNINITIALISED; dead here
      return NULL (no SetLastError)
```
Virtual path: if the heap is not GROWABLE `status = 0xC0000023` and fail; else as in 4.4. The finally unlocks; `HEAP_ZERO_MEMORY` is not re-applied (fresh pages are zero).

### 5.3 RtlFreeHeap 0x00149F5E (H)

```
if (Ptr == NULL) return TRUE;     Flags |= Heap->ForceFlags;   B = Ptr - 0x10;
__try { if (!(Flags & 1)) Enter(lock);
  if (B->Flags & 0x08) {                                       // virtual block
      V = B - 0x20; unlink V from Heap->VirtualAllocdBlocks; Leave(lock); locked = 0; RegionSize = 0;
      if (NtFreeVirtualMemory(&V, &RegionSize, MEM_RELEASE) < 0) ok = FALSE;
  } else {
      FreeSize = B->Size;  F = RtlpCoalesceFreeBlocks(Heap, B, &FreeSize, FALSE);          // previous first, then next
      if (FreeSize < 0x80)  { F->Flags &= 0x10; tail-insert into FreeLists[FreeSize] (bit if it was empty); TotalFreeSize += FreeSize }
      else if (FreeSize >= Heap->DeCommitFreeBlockThreshold(0x100) && Heap->TotalFreeSize + FreeSize >= Heap->DeCommitTotalFreeThreshold(0x1000))
            RtlpDeCommitFreeBlock(Heap, F, FreeSize)
      else if (FreeSize <= 0xFF00) { F->Flags &= 0x10; sorted insert into FreeLists[0]; TotalFreeSize += FreeSize }
      else RtlpInsertFreeBlock(Heap, F, FreeSize)
  }
} __finally { unlock }
return ok;           // BOOLEAN in AL
```
No pointer or signature validation, no double-free test, no HEAP_FREE_CHECKING fill, no HEAP_DISABLE_COALESCE_ON_FREE test (coalescing is unconditional). No `SetLastError`.

### 5.4 RtlReAllocateHeap 0x0014A12E (H for the structure, M for the fine print of the shrink split)

```
if (Ptr == NULL || Size > 0x7FFFFFFF) return NULL;     // silent, before locking
Flags |= Heap->ForceFlags;  if (Size == 0) Size = 1;
AllocationSize = (Size + Heap->AlignRound) & Heap->AlignMask;
if ((Flags & 0x3C000100) || Heap->PseudoTagEntries /*+0x17C*/ || (Block->Flags & 2)) AllocationSize += 0x10;        // extra area
__try { if (!(Flags & 1)) { Enter(lock); locked = 1; Flags ^= 1; }                // inner calls then skip the lock
  B = Ptr - 0x10;
  __try {
    if (!(B->Flags & 1)) goto out;                         // not busy: returns Ptr UNCHANGED (quirk)
    if (virtual) { AllocationSize = roundup(AllocationSize + 0x20, 0x1000); OldUser = CommitSize - B->Size; OldUnits = (B->Size + OldUser)/16 }
    else { OldUnits = B->Size; OldUser = OldUnits*16 - B->UnusedBytes }
    AllocationIndex = AllocationSize >> 4;
    if (AllocationIndex > OldUnits) {                       // grow
        if (!virtual && RtlpGrowBlockInPlace(Heap, Flags, B, Size, AllocationIndex)) goto out(Ptr);
        if (Flags & 0x10 /*REALLOC_IN_PLACE_ONLY*/) { Ptr = NULL; goto out }
        Flags &= ~0x3FFC0000; (tag bits from the extra area / SmallTagIndex or'd into Flags<<18 ... only for virtual blocks)
        New = RtlAllocateHeap(Heap, Flags & ~8, Size);      // nested, lock skipped via Flags&1
        if (!New) { if (Flags & 4) RtlRaiseException(NO_MEMORY...); Ptr = NULL; goto out }
        copy the extra stuff if both have it; memmove(New, Ptr, min(Size, OldUser)); if (Size > OldUser && (Flags & 8)) memset(New+OldUser, 0, Size-OldUser);
        RtlFreeHeap(Heap, Flags, Ptr); Ptr = New;
    } else {                                                // shrink or same
        if (AllocationIndex + 1 == OldUnits) { AllocationIndex = OldUnits; AllocationSize += 0x10 }      // never leave a 1-unit tail
        update UnusedBytes (or the virtual Size word); move the extra stuff to the new end; zero-extend if Size > OldUser && (Flags & 8);
        if (AllocationIndex != OldUnits) split off the tail as a free block (merge with a free successor, relink; virtual: partial NtFreeVirtualMemory(MEM_RELEASE) of the tail)
    }
  } __except(GetExceptionCode() != 0xC0000017) { Ptr = NULL }     // filter at 0x14A7BC
} __finally { unlock }
return Ptr;
```

### 5.5 RtlpGrowBlockInPlace 0x00148A3C, RtlpDeCommitFreeBlock 0x0014910E, RtlpExtendHeap 0x00148F87, RtlpFindAndCommitPages 0x00148435, UCR helpers (H, structure as above)

- Grow: `if (Index > Heap->VirtualMemoryThreshold) return 0`. Last-entry case: commit `roundup((Index - OldUnits)*16, 0x1000)` bytes at the entry's end through `RtlpFindAndCommitPages(Heap, Segment[idx], &bytes, B + OldUnits*16)`; the committed
  area is coalesced and inserted as free, then used. Next-free case: needs `OldUnits + next->Size >= Index`; unlinks the next block (bit, TotalFreeSize), takes what it needs, leftover <= 2 units is absorbed, bigger leftover re-inserted behind the grown block (merging with the free block after it).
- Extend (H): loop i = 0..63 over `Segments[]`: a non-NULL segment with `pages <= NumberOfUnCommittedPages && bytes <= LargestUnCommittedRange` -> `RtlpFindAndCommitPages(.., NULL)`; success -> `RtlpCoalesceFreeBlocks` + `RtlpInsertFreeBlock`, return the block. The first NULL slot is remembered. If none fits and the heap is GROWABLE: new segment in that slot (reserve/commit rules above; `Heap->SegmentReserve += ReserveSize` after the reserve succeeds; commit failure releases the reservation) and returns `Segment->FirstEntry`.
- Decommit (H): `Base = roundup(FreeBlock+0xFFF, 0x1000)` .. page-aligned end of the block; fragments of exactly 1 unit are avoided by decommitting one page less; calls `RtlpCreateUnCommittedRange`, `NtFreeVirtualMemory(&addr, &size, MEM_DECOMMIT 0x4000)`, `RtlpInsertUnCommittedPages`; fixes `NumberOfUnCommittedPages`, re-inserts head and tail fragments with correct `PreviousSize`/flags.
- Find-and-commit (H): see table 1.1; keeps `LargestUnCommittedRange` correct (zeroed when the largest range is consumed and recomputed from the list at 0x1485A5).

---

## 6. Call-site counts (static, raw rel32 `call`/`jmp` scan; "fn rows" = distinct `functions.csv` rows, which undercounts functions Ghidra has no row for)

"Game" below means a site in game code: outside XAPILIB 0x146000-0x14C000, the CRT 0x17BF00-0x184000, and the XDK sections (D3D/DSOUND/XPP/XGRAPHC). By the raw `origin` column
of `functions.csv` several CRT and XAPI rows count as `game` (the row origin of the CRT/XAPI wrappers is `game`), so the first column differs a little from the origin-column count.

| Entry | Total sites | True game sites (fn rows) | Other | Notes |
|---|---|---|---|---|
| 0x4A8F0 malloc | 961 | **960 (417)** | 1 CRT (the 0x17D71B thunk) | the only route to `_malloc` (no function-pointer or vtable reference exists); callers spread over the whole game |
| 0x4A900 free | 1414 | **1410 (523)** | 4 CRT (0x17D6B5, 0x17D6FA, 0x182AC2, the 0x17D716 thunk) | **403 of the 1410 sites are in one blob (row FUN_00186B80, 0x186B80..0x18CB00) of C++ unwind funclets `mov eax,[ebp-0x10]; push eax; call 0x4A900; pop ecx; ret`** (the `delete` of a failed `new` in a constructor; reachable only through exception unwinding); 3 more sit in 0x18CA30-0x18CAF0; the rest are spread over the game (largest: 0x20000-0x3FFFF, 326 sites) |
| 0x17C953 `_malloc` | 8 | 1 (the 0x4A8F0 thunk) | 7 CRT | `std::exception` ctor, `_realloc` (NULL ptr), `__mtinitlocknum`, `___onexitinit`, `__getbuf`, `FUN_001811EE`, dead `__setmbcp` |
| 0x17C965 `_free` | 19 | 1 (the 0x4A900 thunk) | 18 CRT (9 fns) | EH runtime, `_freeptd`-shaped 0x17E47A (x9), `__mtinitlocknum`, `__fclose_lk`, `__freebuf`, ... |
| 0x17D71B operator new | 1 | 1 (0x1681A8) | | in FUN_00168130 |
| 0x17D716 operator delete | 2 | 1 (0x1681E1, same function) | 1 XGRAPHC (XGCompressRect +0x8E0) | |
| 0x17E64C `_realloc` | 2 | 0 | 2 CRT (`__onexit_lk` 0x17C491, 0x17C4A6) | the only realloc users: the atexit table (starts 0x80 bytes, doubles up to 0x800, then +0x800) |
| 0x17E807 `_msize` | 1 | 0 | 1 CRT (`__onexit_lk`) | |
| 0x180D39 `_calloc_crt` | 4 | 0 | 4 CRT (3 fns: 0x17E3F8, `_mtinit` 0x17E58F, 0x1814F1 x2) | |
| 0x1497DC RtlAllocateHeap | 13 | **9** | 2 XAPI (0x14A83E, realloc), 2 CRT (0x17C900, 0x180D39) | |
| 0x14A821 HeapFree | 12 | **11** | 1 CRT (`_free`) | |
| 0x149F5E RtlFreeHeap | 3 | 0 | 3 XAPI (0x14A821, 0x14A85B, realloc) | |
| 0x14A12E RtlReAllocateHeap | 2 | 0 | 2 CRT (both in `_realloc`) | |
| 0x148E3A RtlSizeHeap | 1 | 0 | 1 CRT | |
| 0x14A805 HeapDestroy | 1 | **1** (0x1436D0) | | |
| 0x14A838 GetProcessHeap | 25 | **19 (15)** | 6 CRT | |
| 0x14A83E LocalAlloc | 25 | **14** | 2 XAPI (0x146B52 XCalculateSignatureBegin helper, 0x14AF17), 9 D3D (in 9 fns) | game flag operand is **0x40** at every game site -> HEAP_ZERO_MEMORY |
| 0x14A85B LocalFree | 31 | **16** | 3 XAPI (0x146BE7, 0x14AF17 x2), 12 D3D (10 fns) | |
| 0x1493B8 RtlCreateHeap | 1 | 0 | 1 XAPI (XapiInitProcess) | |
| 0x1489AD RtlDestroyHeap | 1 | 0 | 1 XAPI (HeapDestroy) | |
| 0x145A2F VirtualAlloc | 22 | 22 | | 21 `.text` + MMATRIX 0x1BB690 (the MMATRIX stack create the M9/M10 specs deferred) and 0x14C910 (angle table, deferred by M10) |
| 0x145A5D VirtualFree | 112 | 112 (55 fns) | | e.g. 13 sites in 0x2F420, 13 in 0x31950; MMATRIX 0x1BB720 |

### 6.1 The game's own allocators: functions that call the Rtl layer directly

All call `GetProcessHeap()` (0x14A838) first and pass **flags = 0** (verified by the instruction stream and, for 0x174CB0, 0x175F60 and 0x178C40, the Ghidra decompile). They are the media/stream
classes in 0x16xxxx-0x179xxx (COM-style HRESULTs 0x800401F0/F1, 0x8007000E; a RIFF/WAVE `fmt ` chunk reader at 0x1734B0), not CRI.

| Function | Alloc (0x1497DC) | HeapFree (0x14A821) | Notes |
|---|---|---|---|
| 0x0016B8D0 (no Ghidra function; row 0x16B8A0 ends at 0x16B8CA) | 1 (+0x42) | 1 | WAVEFORMATEX-like buffer replace: frees [obj+0x248], allocs `[fmt+0x10] + 0x12` bytes |
| 0x0016C6A0 (2180 bytes) | 1 (+0x5BB), size = `ecx * k` | | |
| 0x001734B0 (no Ghidra function; row 0x173440 is the 61-byte constructor) | 1 (0x1735F7: `max(chunkSize, 0x12)`) | 1 (0x173863) | RIFF/WAVE `fmt ` reader (SEH frame) |
| 0x00174CB0 | 1 (size `param_3`) | | |
| 0x00175070 | 1 | 1 (x2 GetProcessHeap) | |
| 0x001751B0 | 1 (`[ebx+0x20]`) | 1 | |
| 0x00175F60 (486) | 1 (`[param_2+0x18]`) | | copies a buffer (rep movsd) |
| 0x001766D0 (no Ghidra function; row 0x176630 is 110 bytes) | 1 | | |
| 0x00178C40 (307) | 1 (`[this+0x24]`) | | file open + buffer |
| HeapFree only: 0x0016E5E0, 0x0016E7E0, 0x001739E0, 0x00175AF0, 0x00176BB0, 0x00179250, and **0x001436D0** (pool teardown: `HeapFree(h=[obj+8], 0, [obj+0xC]); HeapDestroy([obj+8])`, gated by `[obj+4] != 0`; see 7) | | 7 | |

LocalAlloc/LocalFree game users (flag 0x40 = zero-init everywhere): the 0x14E2F0-0x159F80 file/stream loaders
(`LocalAlloc(0x40, GetFileSize(h))` pattern, GetFileSize = 0x1463C6): LocalAlloc in 0x14E2F0, 0x14EF20, 0x14F1E0, 0x1516D0, 0x151B00, 0x152060, 0x152170, 0x153890, 0x154E40, 0x154EE0, 0x1559D0, 0x157FC0, 0x159E90, 0x159F80;
LocalFree in 0x14E2F0, 0x14EF20, 0x14F1E0, 0x1516D0, 0x151B00, 0x152060, 0x152110, 0x1521B0, 0x153890, 0x154E70, 0x154EE0, 0x154FD0, 0x1559D0, 0x157FC0, 0x159E20, 0x159E90.
XAPI's own users: 0x146B52 (`LocalAlloc(0, 0x7C)` for `XCalculateSignatureBegin`; `XCalculateSignatureEnd` 0x146BE7 `LocalFree`s it; 41 + 29 game sites of End/Update, save-game signing) and 0x14AF17.
D3D section users (9 alloc sites, 12 free sites: SetLight, CreateVertexShader/PixelShader, CreateVertexBuffer/IndexBuffer, CreateTexture/StandAloneSurface, DestroyResource, ...): flags 0 or 0x40; the hybrid host
replaces D3DDevice_SetLight, Create/DeleteVertexShader, Create/DeletePixelShader, CreateVertexBuffer, CreateIndexBuffer, CreateTexture/VolumeTexture/ImageSurface and Release, so these paths are bypassed there (the remaining native ones were not traced).

### 6.2 `realloc`-reachable sizes

`__onexit_lk` (0x17C45D): `size = _msize(table)`; when full: `new = realloc(table, 2*size if size < 0x800 else size + 0x800)`; on failure retry `size + 0x10`. The table starts at `_malloc(0x80)`. So `RtlReAllocateHeap` and
`RtlSizeHeap` are exercised only when the program has registered more atexit handlers than the table holds (32 entries at 4 bytes), mostly C++ static destructors; the game has 27 direct `_atexit` call sites. Whether the
run reaches the growth is unmeasured.

---

## 7. Threads and serialization

- **Serialization:** the process heap is created **without** `HEAP_NO_SERIALIZE` and without a caller lock, so it owns an embedded `RTL_CRITICAL_SECTION` at `Heap+0x610`. Alloc, free and realloc take it with the kernel's
  `RtlEnterCriticalSection` (0x1C4064) unless the per-call flags have bit 0 (nothing in the game passes it) and release it with `RtlLeaveCriticalSection` (0x1C4060) in a `__finally`; realloc keeps it across its nested alloc and free by setting
  `Flags |= 1` for them. `_msize`/`RtlSizeHeap` and `RtlDestroyHeap` do not lock. The kernel's implementation (`libs/xkrnl/src/rtl_critical_section.cpp`) keeps `LockCount` (-1 free), `RecursionCount` and `OwningThread` (the KTHREAD) in the guest structure;
  at rest they read -1 / 0 / NULL, and the dispatcher header of the embedded event sits in the same 0x1C bytes. The allocator must keep going through these kernel calls (they are also run-token preemption points in deterministic mode).
- **Which threads allocate** (static reach through direct calls plus the notes of the M4b survey, `2026-10-05-m4b-survey.md` sections 1.3, 5, 8.2):
  - the **game main thread** (XAPI thread 8: start routine 0x147FB4 -> 0x6F9E0; runs XapiInitProcess first) does essentially all allocation, and is the only allocator on the boot-to-garage path: exactly five guest threads exist there (ids 8, 12, 16, 20, 24);
  - the four **CRI threads** (0x13B180 idle counter, 0x13B1C0 / 0x13B230 vsync, 0x13B2A0 ADX/SVM server) have **no heap entry reachable by direct calls**; CRI code (0x13A9E0-0x143300) calls neither `_malloc` nor `free`. The game allocates CRI's work areas on the main thread. Callbacks through function pointers were not followed;
  - **DSOUND** never calls the heap: its pool uses `ExAllocatePoolWithTag` (`DSound_CMemoryManager_PoolAlloc`), and the host's mixer/DPC runs no allocator; **XPP** and MU code use `ExAllocatePool`; the **vblank callback** (0x15F9D0) and the host timer/DPC thread reach no allocator;
  - **later or optional game threads** that do allocate (statically): the save-I/O worker **0x127F70** (-> 0x12E240 -> `malloc`/`free`, `LocalAlloc` through XCalculateSignature, `_calloc_crt` through the CRT's file code), the memory-unit info thread **0x12F220** (-> 0x12DC50 -> XCalculateSignatureBegin `LocalAlloc`, `sprintf`/stdio internals -> `_malloc`/`_free`/`_calloc_crt`), and the two CRT `_beginthread`-shaped threads **0x17B390 / 0x17BC00** (class `MThread`, `std::vector<DWORD>` growth through `malloc`). None of them occurred on the boot-to-garage path (M4b survey 8.2); they appear in save and later paths (M4c). In deterministic mode one guest thread runs at a time, so heap contention does not happen there; in normal mode it can.
- `HeapDestroy` (0x14A805) has one call site, in the pool teardown 0x1436D0 (reached from 0x143740 <- thunk 0x140100 <- 0x13AF90), which first requires `[pool+4] != 0`. A non-process heap can only come from `RtlCreateHeap`, which has no second caller,
  so the path looks unreachable; it was not traced to where `[pool+8]` is written (the pool entries at 0x269D80..0x26A080 are filled by code that addresses them by computed offsets). If it ever ran with the process heap, the whole heap would be torn down.

---

## 8. Which paths are live for this binary (what a decomp can drop or must keep)

| Feature | Verdict | Evidence |
|---|---|---|
| process heap creation (Flags 2, no user base, no commit routine, no user lock, defaults) | **live** | only caller 0x14AE3E |
| `HeapBase != 0`, `CommitRoutine`, `NtQueryVirtualMemory`, user lock (`Lock != 0`), `HEAP_NO_SERIALIZE` heaps | dead | the only create passes 0, 0, 0 |
| NtGlobalFlag-shaped tagging (0x800) and `DISABLE_COALESCE` (0x200000) | dead | [0x27DCD8] has no writer |
| `HEAP_GENERATE_EXCEPTIONS` -> `RtlRaiseException` (alloc, realloc) | dead for all callers found | direct game flags are 0, `LocalAlloc` gives 0/8, CRT gives 0/8, `ForceFlags` = 0 |
| `HEAP_REALLOC_IN_PLACE_ONLY` | dead | CRT `_realloc` passes 0 |
| `FILL_PATTERN` blocks and the `RtlCompareMemoryUlong` calls | dead | nothing sets block flag 4; the call result is not used anyway |
| `EXTRA_PRESENT` on normal blocks / tag bits | dead (virtual blocks only) | the allocator never sets flag 2 on a normal block |
| `HEAP_ZERO_MEMORY` | **live** | `LocalAlloc(0x40)` everywhere in the game, `_calloc_crt` |
| exact-fit, bitmap-search, large-list, extend-with-new-segment, split/absorb, coalesce on free, decommit | **live** (a 17 MiB peak and an 8 MB segment were seen in the M4b measurements); the decommit and virtual-block paths are plausible but unconfirmed | |
| virtual (large) blocks, >= 0xFEFF1 bytes | possible; unconfirmed | `Max single request 8192 KB` in the M4b run was the Nt segment, not a block |
| `realloc`/`_msize`/in-place grow/shrink | **live only through `__onexit_lk`** | no other caller |
| CRT `__active_heap == 3` branch with `_lock`/`_unlock` | dead | 0x27E060 never written |
| CRT `_newmode`/`__callnewh` retry | dead | both 0 |
| `RtlDestroyHeap` / `HeapDestroy` | dead as far as found | section 7 |
| `SetLastError` on failure in VirtualAlloc/VirtualFree | live only on failure | |

---

## 9. Subtleties a bit-exact decomp must keep

1. **The heap is hashed whole.** `game_globals` (0x1EB760-0x27E074) holds 0x27DCD4; `heap` holds every committed page of every `NtAllocateVirtualMemory` reservation (M4b-D8), which is the whole XAPI heap: headers, free-list pointers,
   the in-use bitmap, `TotalFreeSize`, segment records, uncommitted-range records, the critical section, **and stale bytes** (the +8..+0xF of an allocated header keeps its last free-list pointers; freed user data keeps its contents; an un-zeroed allocation returns the previous contents). Every pointer value depends on the kernel arena's addresses (fixed in deterministic mode).
2. **List discipline.** Lists 1..127 are filled with `InsertTailList` and drained from the tail (LIFO). List 0 is sorted ascending with insertion **before** the first element whose size is >= the new size (`bx <= [esi-8]` breaks), and an allocation takes the **first** block >= the request from the head, preceded by the test that the tail (largest) is big enough. The bitmap bit is XOR-cleared when a list empties and OR-set when a block goes into an empty list (list 0 has no bit).
3. **Rounding chain.** CRT: size 0 -> 1, round to 16. Rtl: size 0 -> 1, `(Size + 0x1F) & ~0xF`. `UnusedBytes` is a byte (`AllocationSize - Size`, +0x10 for an absorbed unit); `HeapSize` reads it back, so `malloc(20)` reports 32.
4. **1-unit rules.** A split remainder of exactly 1 unit is absorbed into the allocation (size and unused bytes change); a free-run of 0xFF01 units is split 0xFEF0 + 0x11; the decommit code avoids 1-unit fragments (0x101 trick); realloc never shrinks by exactly 1 unit.
5. **`LAST_ENTRY` bookkeeping.** `Segment->LastEntryInSegment` is updated at every split/merge that creates or moves the last block; the `PreviousSize` of the block after a changed block is rewritten unless the changed block has LAST_ENTRY; free blocks keep only the LAST bit of the old flags.
6. **Segment growth:** the new segment's reserve is `max(request + 0x1000, Heap->SegmentReserve)` and then `Heap->SegmentReserve += reserved` (the default 1 MB doubles each time); reserve failure halves down to the minimum; commit is `max(request + 0x1000, SegmentCommit)`; `NtAllocateVirtualMemory` is called with PAGE_READWRITE (4) and the Xbox 5-argument signature; `MEM_NOZERO` is `0x800000` and appears only on the large-block call.
7. **Zero fill happens after the unlock** and covers exactly `Size` bytes. `RtlAllocateHeap` does not validate the heap pointer or the `Size` (no overflow check; `_nh_malloc` and `_calloc_crt` reject > 0xFFFFFFE0 first; `LocalAlloc`/`HeapAlloc` callers do not).
8. **`RtlFreeHeap` validates nothing** (no signature, no busy-bit check, no double-free detection). `RtlReAllocateHeap` returns the pointer unchanged for a non-busy block and swallows every exception except STATUS_NO_MEMORY (so an access violation inside it returns NULL). `RtlDestroyHeap` returns 0 always.
9. **Locking must stay the kernel's**: `RtlEnterCriticalSection(Heap->LockVariable)` (reads `Heap+0x580`, not a fixed address) and `RtlLeaveCriticalSection`, with the nested-call `Flags ^= 1` trick in realloc, and `_msize` taking no lock.
10. **Exception record quirk (dead path):** `ExceptionAddress` is left uninitialised on the stack when STATUS_NO_MEMORY is raised.
11. **Kernel results the code consumes:** `NtAllocateVirtualMemory` writes back the page-rounded `RegionSize` and the base (the large-block `CommitSize`/`ReserveSize` and the `UnusedBytes` word derive from it); the partial `MEM_RELEASE` in realloc and the `MEM_DECOMMIT` in decommit are implemented by `xkrnl` (`mm.cpp`) as decommits.
12. **CRT effects:** `malloc(0)` returns a 16-byte-payload block (size 1 -> 16); `realloc(p,0)` frees and returns NULL; `realloc(p,size > 0xFFFFFFE0)` returns NULL without touching `p`; `free(NULL)` does nothing; `_calloc_crt` multiplies without an overflow check.
13. **Native-code readers of the process heap:** 0x14A838/0x14A83E/0x14A85B read `[0x27DCD4]` directly and XapiInitProcess stores it, so the global must keep the heap pointer even if the allocator is replaced (gap_notes row 0x14A838).

### 9.1 Seams the C++ will need

The game core depends only on `xmem`, so the portable allocator needs seams (not decided here): virtual-memory reserve / commit / decommit / release with the Xbox `NtAllocateVirtualMemory`/`NtFreeVirtualMemory` semantics and the
kernel critical section (`RtlEnter/Leave/InitializeCriticalSection`), `RtlRaiseException` (dead), `SetLastError` through `xapi::Services` (VirtualAlloc/VirtualFree/HeapDestroy), and guest-memory access to `HEAP`/`HEAP_SEGMENT` through `xmem::GuestPtr` with
`static_assert`s on the sizes above. A/B (`--ab`) cannot compare an allocator call by running the original first (the second run would allocate again, and kernel reservations are not rolled back); the existing `heap` hash region in `integration_diff` is the natural check, plus unit tests on a
`GuestMemory` buffer with a scripted `NtAllocateVirtualMemory`.

### 9.2 Suggested bottom-up order (M9-D4: a function only after its callees)

0. leaves: 0x14B6C0 (inline), 0x148991, 0x148381, 0x148E3A (RtlSizeHeap), 0x14A838; the kernel calls are seams
1. 0x148897 (insert free block), 0x1485C0, 0x148261
2. 0x1483A2, 0x1485F2, 0x148435
3. 0x148E69, 0x14910E, 0x148A3C
4. 0x148F87, 0x1493B8 (create; only to keep the chain closed), 0x1489AD
5. 0x1497DC, 0x149F5E
6. 0x14A12E, then wrappers 0x14A821, 0x14A83E, 0x14A85B, 0x14A805
7. CRT: 0x17C900 -> 0x17C927 -> 0x17C953 (+ thunk 0x4A8F0), 0x17C965 (+ thunk 0x4A900), 0x17E64C, 0x17E807, 0x180D39
8. VirtualAlloc 0x145A2F / VirtualFree 0x145A5D (needs `XapiSetLastNTError` 0x146457 / `SetLastError` 0x146429 as seams); this unblocks the M10-deferred 0x14C910 and MMATRIX 0x1BB690 / 0x1BB720.
The CRT chain has a **cycle in dead code**: `_free` -> `_lock(4)` -> `__mtinitlocknum` -> `_malloc`, only inside `__active_heap == 3`; treat `__active_heap` as the constant 0 (document the BSS evidence) to break it.

---

## 10. Open questions and what was not verified

1. No dynamic run: which size classes, how many segments, whether the virtual-block, decommit, in-place-grow and `realloc` paths execute on the boot-to-garage path is unmeasured. A one-off trace of (entry, args, result, `TotalFreeSize`) from a deterministic run would settle the live-path list and could double as a replay oracle for the unit tests.
2. The XDK names of the Rtl functions are unknown; section 1 uses the NT5.1 names for readability only.
3. `[pool+8]` (the handle `0x1436D0` passes to `HeapFree`/`HeapDestroy`) was not traced to its writer.
4. Indirect calls (CRI callbacks, vtable calls of the stream classes) were not followed, so "no allocation on the CRI threads" means "no direct call path".
5. The shrink-and-split tail of `RtlReAllocateHeap` (0x14A2B0-0x14A60E) and the grow-from-next-block details of 0x148A3C were read at the level of structure; a decomp should still follow the disassembly instruction by instruction there.
6. `xdk.csv` has `unknown` conventions for all of the Rtl block; Ghidra's prototypes (`xapi__FUN_001497DC(void)` and similar) are empty, so the conventions in section 3 need to be entered and the symbols re-exported before registering.
7. The 403 funclet `free` sites (0x186B80 blob) have no per-site function rows; they are reachable only through C++ unwinding.

## Appendix A: raw data used

- Heap-related kernel import slots: 10 NtAllocateVirtualMemory (0x1C3F88), 11 NtFreeVirtualMemory (0x1C3F8C), 13 NtQueryVirtualMemory (0x1C3F94), 64 RtlLeaveCriticalSection (0x1C4060), 65 RtlEnterCriticalSection (0x1C4064), 72 RtlRaiseException (0x1C4080), 76 RtlCompareMemoryUlong (0x1C4090), 77 RtlInitializeCriticalSection (0x1C4094).
- SEH scope tables: create 0x1E0BD8 (filter 0x1493F9, handler 0x149407), alloc 0x1E0BE8 (finally 0x149F48 -> 0x149F4B), free 0x1E0BF8 (finally 0x14A118 -> 0x14A11B), realloc 0x1E0C08 (finally 0x14A7EF) and its inner entry (filter 0x14A7BC, handler 0x14A7D0).
- XBE header (file offsets, image base 0x10000): init flags 0x5 at 0x124, PE stack commit 0x10000 at 0x130, PE heap reserve 0x100000 at 0x134, PE heap commit 0x1000 at 0x138.
- Free-list search tables in the allocator: bitmap dword k starts list `32*k`; the unrolled cases add 0x100 to the head address per dword (`Heap+0x180`, `+0x280`, `+0x380`, `+0x480`).
- The survey was made with throwaway capstone scripts (call-site scans, reachability, per-function disassembly), which are not kept.
