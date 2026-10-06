# M11: The heap — Design

- **Date:** 2026-10-06
- **Status:** Accepted for implementation. The controller took the decisions under the user's standing instruction to finish the project autonomously. The work runs inline (AGENTS "How work is organised").
- **Parent specs:**
  - the umbrella, `2026-10-01-jsrf-decomp-architecture-design.md` §11 ("Ongoing: game decomp");
  - M9, `2026-10-06-m9-portable-game-code-design.md` (the portable core, footprints, the portable check);
  - M10, `2026-10-06-m10-math-library-design.md` (the seams, the comparison rules). M11 follows both unchanged.
- **Starting point:** M10 is merged.
  - 99 of the game's 4,795 functions are replaced.
  - M10 deferred five functions that call XAPI's `VirtualAlloc`/`VirtualFree`: MMATRIX's 0x001BB690 and 0x001BB720, and the angle table's 0x0014C910, 0x0014CAA0 and 0x0014CAD0 (M10-D7).
- **Surveys:**
  - `docs/superpowers/notes/2026-10-06-m11-heap-survey.md`: the allocator chain, its structures, live and dead paths, threads;
  - `docs/superpowers/notes/2026-10-06-m11-crt-survey.md`: the 195 functions in the CRT's address ranges that `functions.csv` calls game code.

## 1. Goal and exit criteria

**Goal.** Make the memory allocator the game calls portable, so that game code which allocates can be decompiled bottom-up (M9-D4).

The allocator is a chain of functions statically linked into the XBE. The hybrid host runs all of it natively today:
- the CRT's `malloc`/`free`/`realloc`/`_msize`/`_calloc_crt`;
- XAPI's `HeapAlloc`-level wrappers and `LocalAlloc`/`LocalFree`;
- the NT 5.1 `RtlHeap` that XAPILIB carries (survey §1), and XAPI's `VirtualAlloc`/`VirtualFree`.

The game calls `malloc` from about 960 sites and `free` from about 1,410. Until the chain is portable, no function that allocates can be decompiled.

Three things come with it:
- the five functions M10 deferred;
- a portable mapping of the CRT helpers that game code calls most (`_ftol`, `floor`, `ceil`, the memory and string functions);
- a correction of `functions.csv`'s origins. 167 functions in the CRT ranges are library code that the export calls game code (CRT survey), so `decomp_progress` counts them toward the game.

**Exit criteria.**
1. **Origins (M11-D5).**
   - `symbols/library_overrides.csv` names the library of the CRT survey's 129 CRT-family and 38 XDK rows.
   - `ExportSymbols.java` applies it, and the symbols are re-exported.
   - `validate_symbols.py` checks that every override is reflected.
   - `decomp_progress` counts only real game functions.
2. **Kernel services (M11-D2).**
   - `game/kernel.h` declares the kernel calls the allocator makes, as a table that `game_hybrid` fills at boot with `xkrnl`'s implementations.
   - Unit tests run the allocator over a fake kernel on a `GuestMemory` buffer, on every target.
3. **The allocator (M11-D1, D3).**
   - Every live function of the chain (§4) is decompiled into `game/src/xapi/` and `game/src/crt/`, with a row and unit tests.
   - Unit tests check the heap's bytes after create, allocate (exact fit, split, absorbed unit, list 0, bitmap search, extend), free (coalesce, decommit), reallocate, size, and large blocks, against hand-worked layouts.
   - A dead path is checked and stops loudly (M11-D4).
4. **Verification in the game (M11-D3).**
   - A run with every replacement matches the pristine hash log past frame 4000 in `integration_diff`. The `heap` region is hashed every frame (M4b-D8), so that is a byte-for-byte check of the whole heap.
   - `integration_save` passes with the allocator replaced: the save path allocates on the save thread.
   - The allocator's rows that call the kernel or relink free lists are marked lockstep-only: `--ab` refuses them with the reason, and `integration_diff`'s A/B pass leaves them out and lists them. The five that only read, or write memory a footprint names (`RtlSizeHeap`, the extra-area pointer, the return of a range record, `GetProcessHeap`, `_msize`), are ordinary A/B rows (M11-D3).
5. **The deferred five.**
   - 0x001BB690, 0x001BB720, 0x0014C910, 0x0014CAA0 and 0x0014CAD0 are decompiled.
   - The angle table's FSINCOS becomes an x87 seam with a portable and an exact body (M10-D2).
6. **CRT mapping (M11-D6).** `game::truncate_to_int64` joins `convert.h`, and AGENTS lists the portable form of each CRT helper.
7. **Builds and docs.**
   - Both Windows presets and x64 build warning-free, and all their tests pass.
   - `scripts/portable_check.sh` passes.
   - AGENTS, README and the umbrella give the milestone's status.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M11-D1 | **The allocator is decompiled bit for bit, into the game core.** The XBE's `RtlHeap`, XAPI wrappers and CRT front end go into `game/src/xapi/` and `game/src/crt/`, beside the game's own code. They use the same rows, the same unit-test fixture and the same portable check.<br><br>Readable names (`heap::allocate`, `heap::free_block`, `crt::malloc`) carry the NT 5.1 name in their comment. Guest structures (`Heap`, `HeapSegment`, `HeapEntry`, the uncommitted-range records) are Xbox-layout structs with `xmem::GuestAddr` links and `static_assert`s on every offset the code uses (survey §4). The allocator's functions also take and return guest addresses, not host pointers (an exception to AGENTS' rule for parameters): every value they handle is compared with or stored into guest links, or handed to the game. An in/out scalar the caller owns (the size `coalesce_free_blocks` and `find_and_commit_pages` update) stays a host pointer, as AGENTS' rule has it.<br><br>Each function's behaviour is read instruction by instruction from the disassembly, as for the game's own code. | The heap's state is guest-visible and hashed, and the game stores its pointers. So the allocator is part of the program's behaviour, not a service to reimplement, unlike `libs/xapi`'s input or time functions. A native build needs it portable all the same. |
| M11-D2 | **The core reaches the kernel through one table of services.** `game/include/game/kernel.h` declares `game::kernel::Services`, with function pointers for:<br>- `allocate_virtual_memory` and `free_virtual_memory` (the Xbox `NtAllocateVirtualMemory` and `NtFreeVirtualMemory`, guest addresses in and out);<br>- `initialize_critical_section`, `enter_critical_section` and `leave_critical_section` (on a guest `RTL_CRITICAL_SECTION`);<br>- `set_last_error`, and `set_last_nt_error` (XAPI's thread error, which the original keeps in the thread's TEB).<br><br>`game_hybrid`'s `install_kernel_services()` fills the table at boot with `xkrnl`'s implementations, which are the same functions the guest reaches through its thunks. Unit tests install a fake kernel over `GuestMemory`. A null service stops the program with a message.<br><br>Every call keeps the original's order: a critical section entered where the original enters it is also a run-token preemption point in deterministic mode. | The core stays dependent on `xmem` alone, as M9-D3 keeps it. A native runtime fills the same table. One table, filled once, follows the x87 hooks of M10-D2. |
| M11-D3 | **The allocator is verified by lockstep, not A/B.** A/B runs the original first and then restores a snapshot of memory. An allocator call also reserves and commits pages in the kernel, which no snapshot rolls back, so the second run would see a different kernel.<br><br>So a row can be marked `lockstep_only(reason)`. A row that only reads, or writes only memory a footprint names, stays an A/B row: `RtlSizeHeap`, the extra-area pointer, the return of a range record (with a footprint), `GetProcessHeap` and `_msize`. A lockstep-only row:<br>- `--ab` refuses it, with exit code 1 and the reason;<br>- `integration_diff`'s A/B pass leaves it out and lists it.<br><br>What checks these rows:<br>- the hash compare of `integration_diff`, whose `heap` region covers every committed page of every reservation, metadata and stale bytes included (survey §9.1), with both runs scrubbing the guest stack (M11-D8);<br>- `integration_save` (the save thread allocates);<br>- the unit tests;<br>- `bisect_replacements.py`, when a set diverges.<br><br>Rows can be enabled one at a time, because the C++ and the original share one data structure. | The heap hash is stricter than A/B would be: it compares the whole heap every frame, not one call's results. |
| M11-D4 | **Dead paths are checked, not decompiled.** A feature the survey shows is dead in this binary is not decompiled (§8): user heap bases, commit routines and locks, tagging, tail and fill checking, `HEAP_GENERATE_EXCEPTIONS`, `HEAP_REALLOC_IN_PLACE_ONLY`, the CRT's `__active_heap == 3` and `_newmode` branches, and `RtlDestroyHeap` of the process heap.<br><br>The C++ tests the condition that would enter it and calls `game::unreachable("<what>, <evidence>")`, which logs and stops. A cheap dead test that changes nothing (a flag bit `ForceFlags` never sets) stays as the original wrote it, and so does `HEAP_REALLOC_IN_PLACE_ONLY`'s failure, a plain return of 0 with a unit test. A commit routine stops in both places that test for one (`RtlpFindAndCommitPages`, `RtlpDeCommitFreeBlock`), and so does a size that wraps to 0 units in `RtlAllocateHeap`, whose original would write past the in-use bitmap.<br><br>`RtlReAllocateHeap`'s swallowing of an access violation (survey §9 item 8) happens only on a corrupt heap, and is outside the contract. | Decompiling dead code costs reading time and adds untestable branches. Checking its entry condition keeps the claim honest: if it is ever reached, the program says so instead of running wrong code. |
| M11-D5 | **Origins are corrected by an override file.** `symbols/library_overrides.csv` (`address,library,reason`) names the library of every function that the CRT survey identifies as library code but the export calls game code: 129 are `CRT`, 31 are `XAPILIB` and 7 are `XGRAPHC`. It follows `redirect_overrides.csv`. `ExportSymbols.java` reads it in `libraryOf()`, so an override reaches every output alike:<br>- `functions.csv`'s origin;<br>- `xdk.csv`'s rows;<br>- the redirect rule's view of each function's callers.<br><br>`validate_symbols.py` checks that each override is reflected in `functions.csv` and `xdk.csv`.<br><br>The Ghidra project is not changed. The run-time effect is checked in the re-export:<br>- the reclassified XAPILIB functions in `.text` run natively whether `redirect` is yes or no (AGENTS: XAPILIB outside XPP runs natively), so the 11 existing XAPILIB rows that become `redirect=no`, because their callers are now library code, behave as before;<br>- no registration names any of them;<br>- the 7 XGRAPHC rows are the DXT compressor's internals, which only `XGCompressRect` reaches (CRT survey). The game calls `XGCompressRect` (from 0x0014EF20), which runs natively (`redirect_overrides.csv`, spec M3a-D7). Their callers are still labelled game, so the rule would make them `redirect=yes` and trap. `redirect_overrides.csv` makes them `redirect=no` instead, on the same evidence: x87 code that calls nothing but the CRT's `floor` and `_ftol` and has no `fs:` access;<br>- a CRT function is never redirected.<br><br>`decomp_progress` keeps counting origin `game`, and adds one line for the decompiled `xdk`/`crt` functions the game calls. | The progress metric must count the game's code. The XBE's libraries become portable for a different reason: the game calls them. The override file is reviewable, and changes nothing a run depends on. |
| M11-D6 | **Game code maps CRT helpers to portable forms.** When decompiled game code calls a CRT helper, the C++ uses:<br>- `_ftol` (ST0 → EDX:EAX, truncation): `game::truncate_to_int64(double)` (new in `convert.h`; 0x8000000000000000 out of range, as the x87's FISTP). A caller that reads only EAX takes its low dword, `uint32_t(truncate_to_int64(x))`, which differs from `truncate_to_int32` outside int32;<br>- `floor` and `ceil` (0x0017C61D, 0x0017C54F): `std::floor` and `std::ceil` on the double, which are exact;<br>- `memmove`, `memcpy`, `memset`, `strlen`, `strncpy`, `strstr`, `strchr`, `tolower`: the `<cstring>`/`<cctype>` function on the guest bytes, through `xmem::host`;<br>- `malloc`, `free`, `_calloc_crt`, `realloc`: M11's `crt::` functions, with guest addresses.<br><br>`sprintf`/`vsprintf` (the printf engine with x87 float formatting) and C++ exception handling (`_CxxThrowException`, the frame handlers) are not mapped yet; a function that needs them waits. | `_ftol` alone has 432 call sites. A fixed table keeps every decompiled caller consistent. The rest are exact C library equivalents, except the two left open. |
| M11-D7 | **FSINCOS is the second x87 seam.** The angle table build (0x0014C910) gets a `game::x87` function for its FSINCOS sequence, with a portable body (`std::sin` and `std::cos` in double, then rounded as the original stores them) and an exact body in `x87_exact.cpp` (M10-D2). Its unit test compares the two over the table's angles. | The same rule as M10-D2: the hybrid host stays exact, native builds use the platform's functions. |
| M11-D8 | **Comparisons scrub the guest stack below every row's call (`--stack-scrub`).** Decompiled code runs on the host stack (M4b-D13) and writes nothing to the guest stack, but the original wrote its frames there. The game reads stack it never wrote: it copies uninitialized locals into records. The first divergence with the heap replaced was six dwords at 0x1222002C + 0x50·n (frame 2) that hold a `_malloc` return address and a string fragment where the original's frame had left zeros. By frame 3000 there were 1,162 such dwords, while `game_globals` and `game_object` still matched.<br><br>`--stack-scrub` (deterministic mode only) makes the reference run and the test run alike:<br>- every real row goes through its A/B entry;<br>- a replaced row runs its replacement, and a row that is not replaced runs its original with its bytes back for the call, as A/B runs one (`AbServices::runs_original`, `call_original`);<br>- after each call the host zeroes the 4 KB of guest stack below the call's entry save area, clamped to the stack block (`after_call`, `xkrnl::guest_stack_below_entry`).<br><br>The reference (`--replacements none --stack-scrub`) and the test run then both read zeros where the original left frames. An original that lets other code run stops the run (exit code 5), since another thread could then call the row unscrubbed. `integration_diff` and the bisections use it. | Without it, every decompiled function with a large frame breaks the hash compare at the game's first read of stale stack, and lockstep could no longer verify the decomp. With it, the reference differs from the plain original only in values the game read from stack it never wrote. |
| M11-D9 | **The decompiled code is optimized in every configuration.** `game` and `game_hybrid` build with `/O2` (`-O2` elsewhere) in Debug too: `game/CMakeLists.txt` replaces MSVC's Debug defaults `/Od /Ob0 /RTC1` for that directory only, and keeps the debug information and the floating-point options (M9-D6). Unit tests, A/B and the hash compare are unchanged. | Found in M11's final debug suite. With the core unoptimized, the M9-M10 rows ran the title's attract demo at 52-58 fps on the debug build (the pacing floor is 56.94; with the originals, 58-60). Optimized, it ran at 58.7-59.4 in four of five boots, as the originals do. The decompiled code replaces the original's optimized code on the game's real-time path, and every milestone adds more of it. |

## 3. Layout

```
game/include/game/kernel.h        the kernel services table; game::unreachable
game/include/game/convert.h       + truncate_to_int64
game/include/game/x87.h           + the FSINCOS sequence
game/src/kernel.cpp               the table and the dispatch
game/src/xapi/heap.h              Heap, HeapSegment, HeapEntry, the records; the heap's functions
game/src/xapi/heap_*.cpp          create, allocate, free, reallocate, size, the helpers (survey §5)
game/src/xapi/heap_api.cpp        GetProcessHeap, HeapFree, LocalAlloc, LocalFree
game/src/xapi/virtual_memory.cpp  VirtualAlloc, VirtualFree (virtual_memory.h: + the MEM_* and PAGE_* arguments)
game/src/xapi/README.md           the heap's files and the paths the game reaches (risk R3)
game/src/crt/malloc.cpp           _heap_alloc, _nh_malloc, malloc, free, realloc, _msize, _calloc_crt
game/src/math/angle_table.cpp     0x0014C910, 0x0014CAA0, 0x0014CAD0
game/src/matrix/stack.cpp         + 0x001BB690, 0x001BB720
game/hybrid/src/kernel_services.cpp  install_kernel_services(): xkrnl's implementations
game/hybrid/src/x87_exact.cpp     + FSINCOS
symbols/library_overrides.csv     the CRT survey's library names for functions Ghidra left unnamed
tests/game/kernel_fake.h          a fake kernel over GuestMemory: reservations, commits, critical sections
tests/game/heap_fixture.h         an empty process heap's layout and the XBE's heap defaults, over the fake kernel
tests/game/test_heap_*.cpp, test_crt_malloc.cpp (with VirtualAlloc and VirtualFree), test_math_angle_table.cpp
host/ (cli, boot, patch/ab_harness), libs/xkrnl (guest_stack_below_entry)   --stack-scrub (M11-D8)
```

## 4. Inventory

From the heap survey (§1, §8, §9.2). The order is bottom-up:
1. **Leaves:**
   - 0x00148991 (the extra-stuff pointer);
   - 0x00148381 (return an uncommitted-range record);
   - 0x00148E3A (`RtlSizeHeap`);
   - 0x0014A838 (`GetProcessHeap`);
   - the bit scan 0x0014B6C0, inlined into its caller, because 4 bytes cannot be patched.
2. **Free blocks and ranges:**
   - 0x00148897 (insert a free block);
   - 0x001485C0;
   - 0x00148261 (take an uncommitted-range record).
3. **Ranges and commits:**
   - 0x001483A2 (insert uncommitted pages);
   - 0x001485F2 (coalesce);
   - 0x00148435 (find and commit pages).
4. **Segments:**
   - 0x00148E69 (initialize a segment);
   - 0x0014910E (decommit a free block);
   - 0x00148A3C (grow a block in place).
5. **Creation:**
   - 0x00148F87 (extend the heap);
   - 0x001493B8 (`RtlCreateHeap`; its caller `XapiInitProcess` runs natively and is not in scope);
   - 0x001489AD (`RtlDestroyHeap`, M11-D4).
6. **The entry points:** 0x001497DC (`RtlAllocateHeap`) and 0x00149F5E (`RtlFreeHeap`).
7. **Reallocation and wrappers:**
   - 0x0014A12E (`RtlReAllocateHeap`);
   - 0x0014A821 (`HeapFree`), 0x0014A83E (`LocalAlloc`), 0x0014A85B (`LocalFree`), 0x0014A805 (`HeapDestroy`).
8. **CRT:**
   - 0x0017C900 (`_heap_alloc`), 0x0017C927 (`_nh_malloc`) and 0x0017C953 (`_malloc`);
   - 0x0017C965 (`_free`), 0x0017E64C (`_realloc`), 0x0017E807 (`_msize`) and 0x00180D39 (`_calloc_crt`).

   The jump thunks 0x0004A8F0, 0x0004A900, 0x0017D716 and 0x0017D71B stay: each is one JMP, and patching it gains nothing.
9. **XAPI virtual memory:** 0x00145A2F (`VirtualAlloc`) and 0x00145A5D (`VirtualFree`).
10. **The deferred five:** 0x0014C910, 0x0014CAA0 and 0x0014CAD0, then 0x001BB690 and 0x001BB720.

The `__finally` and unlock stubs (0x00149F4B, 0x0014A11B, 0x0014A7EF, 0x0017C9B4, 0x0017E6F3, 0x0017E857) become the C++'s own unlock calls, and get no rows: SEH reaches them only from their parent functions.

Execution may move a function to the deferred list when its disassembly shows something the survey missed. The plan's ledger records each one.

## 5. Execution order

1. Origins: the override file, the export, validation and `decomp_progress`.
2. Seams:
   - `kernel.h` with the hybrid's services and the unit tests' fake kernel;
   - `game::unreachable`;
   - `truncate_to_int64`;
   - the `lockstep_only` row mark, with its `--ab` refusal and its handling in `integration_diff`.
3. The heap, in the order of §4. Each group gets unit tests on the fake kernel and rows, and is checked against the pristine hash log as it lands (a `--hash-compare` run of `new_game.txt`).
4. The CRT front end and the XAPI wrappers.
5. The deferred five, with the FSINCOS seam.
6. `integration_diff`, `decomp_progress`, docs; the full suite on both presets and the portable check; the final review; the PR.

## 6. Risks

| # | Risk | Mitigation |
|---|---|---|
| R1 | A one-byte difference in the heap (a list order, a stale byte, an `UnusedBytes`) makes the hash diverge, and the cause is hard to find. | Rows land in small groups, each checked against the pristine hash log. `--dump-frame` with `tools/lockstep_diff.py` names the heap bytes that differ, and `bisect_replacements.py` names the row. The unit tests check whole heap layouts byte for byte. |
| R2 | A path the survey calls dead is live (a virtual block, a decommit, a destroy). | `game::unreachable` stops the run and names it (M11-D4). The survey's dead list rests on constant BSS words and on the absence of callers. A live path with no unit test is found by the hash compare. |
| R3 | Paths that are live but rare (virtual blocks, in-place growth, decommit) never run in the integration scripts. | Unit tests cover each from hand-worked layouts. The plan measures once, with a temporary counter, which paths `new_game.txt` and the save script reach, and records the result in the heap README. |
| R4 | The kernel services behave differently from the thunk path in deterministic mode (the run token, the stack). | The services call the same `xkrnl` functions that the thunks reach. A replacement already runs on the host stack (M4b-D13), which is where the thunks run them too. The lockstep check would show any difference. |
| R5 | Normal-mode concurrency: a thread other than the game's allocates (the save worker, the memory-unit thread). | The C++ takes the same kernel critical section, at the same points, as the original (survey §7). `integration_save` exercises the save thread. |
