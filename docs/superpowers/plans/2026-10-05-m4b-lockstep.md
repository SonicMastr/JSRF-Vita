# M4b: Lockstep replay — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** a run can be made deterministic (`--deterministic`): from the same XBE, data, warm `Z:` cache and input, every run executes the guest identically, and a per-frame hash log of the game-logic state is the reference that later runs are compared against, down to the first differing dword.

**Architecture:**
- **A fixed guest arena, always on** (M4b-D2). `main()` reserves 512 MB at `0x10000000` before anything else; `xkrnl`'s new `GuestArena` hands out every guest-visible address from it (address-ordered first fit, per-page bookkeeping), and `NtQueryVirtualMemory`, `NtFreeVirtualMemory`, `MmQueryAllocationSize` answer from that bookkeeping. The 32 MB low pool sits at offset 0.
- **Deterministic mode in `xkrnl`** (M4b-D3–D5), switched on by `Config::deterministic`: a `VirtualClock` feeds every guest time source (interrupt time, QPC, KeTickCount, system time, deadlines, timers, KeStall, file times), and a `RunToken` lets exactly one guest thread run at a time. The token changes hands only at kernel blocking points, and the clock moves only when nothing can run (to the earliest deadline) or by 1 µs per guest clock read. Every deterministic behaviour is behind an `if (k.clock)` / `if (k.token)` guard at its call site; normal mode keeps today's code paths.
- **`host/lockstep/`** holds the host side: the CRI glue replacements and their byte-checked patch table (M4b-D6), the token watchdog (M4b-D10), the per-frame region hasher (built optimised in every configuration), the hash log with its header, writer, reader and comparer, `--poke` and `--dump-frame` (M4b-D8, D9, D11). `tools/lockstep_diff.py` names the first differing dword of two dumps.
- **`integration_lockstep`** (new ctest) checks exit criteria 1, 2, 3 and 5 against a warm `--userdata` the test creates with a first boot.

**Tech Stack:**
- C++17 (libs) and C++20 (host, tests); MSVC with CMake presets through `scripts/build.ps1`; doctest 2.4.11;
- Win32 `VirtualAlloc` (fixed reservation), `SuspendThread`/`GetThreadContext` (watchdog EIP sample) in xplat's per-OS files;
- Python 3 (`tools/lockstep_diff.py` and its unittest);
- Ghidra MCP, read-only (Tasks 1–2).

**Spec:** `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md`, the binding design (its §7 is this plan's task order). Evidence: the M4b survey `docs/superpowers/notes/2026-10-05-m4b-survey.md` ("survey §n"; Tasks 1–2 add §8 and §9) and the M4 survey `docs/superpowers/notes/2026-10-05-m4-survey.md` ("M4 survey §n"). Parent: the umbrella design `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (§10 lockstep row, §11 M4).

**Starting point:** branch `m4b` (from `m4`, with M4a merged and its fix round committed), where the M4b spec and survey are committed. This plan is committed by the controller before Task 1; every task's diff then shows only its own change, and Task 1's commit adds survey §8.

---

## Spec amendments

Facts found while writing this plan (code reading and read-only Ghidra) that the spec does not say, or says differently. The task named applies each one to the M4b spec text in the same commit as the code that depends on it (AGENTS rule 4); Task 9 checks that all are in.

| # | Amendment | Applied by |
|---|---|---|
| A1 | **M4b-D6 gets a fourth glue site, `0x0015FA10`.** The game's main loop body `0x00013A80` (fastcall, ECX = the game object) has a second pacing mode: when `game+0x94 == 1` it spins `do { v = 0x0015FA10(); } while (v == game+0x87D0);`, and `0x0015FA10` is just `MOV EAX,[0x00265174]; RET` (the vblank counter the vblank DPC increments). That is a kernel-free spin on a value only a DPC changes; under the token the DPC runs only when the clock moves, which needs the spinner to block, so the run would hang. The deterministic replacement waits for the next field in the kernel (`D3DDevice_BlockUntilVerticalBlank`) when the caller is spinning, then returns the counter. `0x0015FA10` has exactly one caller (the CALL at `0x00013F36`). Pre-flight P2: the replacement returns the counter at once when virtual time has moved since its last return (the counter may already have moved, after a frame that overran) and waits for the next field only when it is called again with the clock unchanged; Task 2 records whether ECX/EDX are live at the 0x13F36 CALL, and if they are, the replacement goes through a register-saving thunk. | Task 2 (verifies, survey §9; spec text), Task 6 (code) |
| A2 | **M4b-D10 counts clock moves as progress.** The watchdog fires when for 10 s of host time the token has neither changed hands nor moved the clock, and not while the holder sleeps for pacing. A single runnable thread that blocks, advances the clock and gets the token back (for example the game thread while every CRI thread is suspended) is making progress although the token never changes hands; a paced holder that sleeps until host time catches up is not stuck. Pre-flight P5: yield (A13) and preemption (A6) hand-offs do not count as progress; only hand-offs at a blocking point or an exit, and clock moves, do. Task 5 fix round 1: only a move that changes the clock counts. | Task 6 |
| A3 | **M4b-D4 file times: every file time the kernel reports is the epoch in deterministic mode**, D: files included, not only `--userdata` ones. The D: files' host times depend on when the user extracted the disc, so they differ between machines as much as the partition files do. | Task 4 |
| A4 | **M4b-D8 exclusions as byte ranges:** `game_object` excludes `[+0x7C, +0x88)` (the dwords Fps, Tps, Tpf the debug overlay of `0x00013A80` prints) and `[+0x87B8, +0x87C8)` (Exec and Draw, two 64-bit microsecond counts printed as `%d` pairs); `game_globals` excludes `[0x00251D40, 0x00251D44)` (the `Object=%d` counter, reset by the same overlay). "Excluded" means hashed as zero bytes, so every region stays a whole number of 8-byte words. Pre-flight P3: every exclusion applies to every region whose runs cover it: the game object lives in the heap, so its two profiling ranges are excluded from `heap` too. Pre-flight P11: `heap` holds only committed pages that are readable (a committed NOACCESS page splits a run). | Task 2 (verifies; spec text), Task 7 (code) |
| A5 | **M4b-D4 read step:** only the token holder's reads move the clock (KeQueryInterruptTime and the QPC replacement). A read from any other host thread (the render loop samples the game's QPC for the pacing line) returns the clock without moving it, otherwise host scheduling would leak into virtual time. The kernel's own reads (deadlines, KeSetTimer, system time, timer expiry) never step. The same rule for `KeStallExecutionProcessor` (pre-flight P17): only the holder's stall moves the clock; another thread's returns at once. | Task 5 |
| A6 | **M4b-D5 preemption points:** a holder that readies a strictly higher-priority thread yields at the end of `KeSetEvent`, `NtSetEvent`, `NtResumeThread`, `RtlLeaveCriticalSection` and `PsCreateSystemThreadEx`, and never at DISPATCH_LEVEL. Readying by I/O completion (which runs while a file object's host lock is held), timer expiry and DPCs takes effect at the next scheduling point, as do DPCs queued with `KeInsertQueueDpc`. A preempted holder goes to the front of the ready order (as NT's KiReadyThread puts a preempted thread at the head of its priority's queue). Task 5 fix round 1 (ruling): there is deliberately no preemption at `KfLowerIrql` or `KeSetBasePriorityThread`, unlike NT: the internal `lower_irql` runs inside the kernel's own scheduling code (`run_queued_dpcs` in the timer `service()`, `finish_guest_thread`), where a hand-off would re-enter the token; a strictly higher-priority thread readied at DISPATCH_LEVEL runs at the holder's next scheduling point. Waits whose deadline has passed are readied at every scheduling point (`wait_for_ready_locked` after `service()`, `yield_locked`, `preempt_point`), which moves no clock; a `Sleep(0)` spin that never reads the clock stays a livelock for the watchdog. | Task 5 |
| A7 | **M4b-D2 details:** `MmAllocateContiguousMemoryEx` honours its `Alignment` argument up to 64 KB (page alignment when smaller; the existing refusal above 64 KB stays); an explicit-base `NtAllocateVirtualMemory(MEM_RESERVE)` must name free arena space, otherwise `STATUS_CONFLICTING_ADDRESSES`; addresses outside the arena (the mapped XBE image) keep answering `NtQueryVirtualMemory`, `NtProtectVirtualMemory` and `MmQueryAddressProtect` from the OS as today. Unit-test kernels without a host-given range reserve their own arena anywhere below 2 GB. Pre-flight P9: 96 MB, not 256. Pre-flight P15: Task 1 lists every explicit-base address the game uses, and Task 3 stops if one lies outside 0x10000000-0x30000000. | Task 3 |
| A8 | **M4b-D11/§4.3 option rules:** `--unpaced`, `--hash-log`, `--hash-compare`, `--poke` and `--dump-frame`/`--dump-dir` all need `--deterministic` (exit code 2 otherwise; Task 7 fix round 1 ruling: in normal mode the heap pages are read after the arena lock is released while other guest threads may free them, and under the token the walk is race-free). The comparer reads the whole reference before the guest starts, so a malformed or mismatched reference is refused with exit code 1; a reference whose last line is incomplete (the reference run was ended by `--run-for` while writing it) ignores that line. Past the reference's last frame nothing is compared, and the run logs `lockstep: reference ends at frame <n>; later frames are not compared` once. Pre-flight P12: `--poke` writes only a 4-byte-aligned dword inside the mapped XBE image (0x00011000-0x00289000), a narrowing of M4b-D11's "one guest dword"; criterion 3 pokes game_globals, which lies there. | Task 7 |
| A9 | **M4b-D9:** recordings carry the header as two `#` comment lines before the script header, in both modes. Nothing checks a recording's header in M4b (only `--hash-compare` refuses a mismatch). | Task 7 |
| A10 | **§5 Verification:** each deterministic run of `integration_lockstep` starts from its own fresh copy of the warm `--userdata` snapshot the test's first boot made, so a run cannot see what an earlier run wrote (XAPI keeps its cache-partition table in `partition0.bin`). | Task 8 |
| A11 | **M4b-D5 deadlock in tests:** "deadlock" is called when no guest thread can run, nothing is scheduled, and guest threads remain. The kernel logs it and calls the host's `lockstep_failed` hook (jsrf.exe: exit code 4). Without a hook (unit tests) the token goes idle, and the next thread that becomes ready (a test's main thread can still signal) takes it. Pre-flight P6: the log line and the hook run with the dispatcher lock let go. Task 5 fix round 1: it is also called when the clock has moved by armed timers alone for 10 virtual seconds, with no guest thread readied and no blocked wait holding a deadline (a DPC that arms its timer again must not hide a deadlock; a wait with no timeout on an armed one-shot KTIMER counts as "no deadline", so such a wait longer than 10 s would be reported — JSRF has none: BlockUntilVerticalBlank's KTIMER wait is replaced, and XAPI's only native timer DPC is XAutoPowerDown's); `wait_for_ready_locked` returns without advancing when no guest thread remains; an exiting thread stays `holder_` through `exit_choose_locked`'s loop, so the clock reads of the DPCs it runs step the clock. | Task 5 |
| A12 | **M4b-D3 pacing origin:** paced deterministic mode maps virtual time 0 to the host time at which the entry thread first holds the token (not the kernel's creation, which comes before the window and the GPU device exist). | Task 5 |
| A13 | **M4b-D5: the token also passes at a zero-length delay.** `KeDelayExecutionThread` with a zero interval (XAPI's `Sleep(0)`; the kernel imports no NtYieldExecution) hands the token to the best ready thread of equal or higher priority, as NT's zero-length delay gives up the CPU, and the holder becomes ready again at the back of the order. A zero-timeout wait on objects stays a poll. Without it, a guest loop that polls with `Sleep(0)` would keep the token. Pre-flight P5: at IRQL >= DISPATCH_LEVEL a zero delay is a poll (no yield: the thread holds the dispatch lock); below it, due timers and queued DPCs run before the yield; the yield is not progress (A2). | Task 5 |

## Global Constraints

- Libraries in `libs/` are C++17; `host/` and `tests/` may use C++20 (umbrella D8).
- Dependency direction: `host → xd3d8, xdsound, xapi → rhi, xshader, xgraphics, xkrnl → xplat`. `host/lockstep/` is host code: it may use every library; no library depends on it. `xapi` reads the virtual clock only through `xkrnl/kernel.h` (`xkrnl::read_virtual_clock_ns`). `xd3d8` learns about lockstep only through a function pointer in its `Services` (`frame_presented`).
- No library includes `<windows.h>` outside its OS-specific source directory (`libs/xkrnl/src/x86/`, `libs/xplat/src/win32/`). The kernel's constant headers (`status.h`, `mm_constants.h`, `io_constants.h`) never share a translation unit with `<windows.h>`.
- **Kernel rules (AGENTS.md, binding):**
  - Lock order: the dispatch lock (raising to DISPATCH_LEVEL), then the timer-queue lock, then the dispatcher lock. Never call guest code while holding the dispatcher lock. Never take the dispatcher lock recursively. The run token's state is guarded by the dispatcher lock (ruling R3), so it adds no lock of its own: a thread that must raise to DISPATCH_LEVEL or take the timer-queue lock (to expire timers and run DPCs) lets go of the dispatcher lock first.
  - Every address the kernel hands out to the guest is below `0x80000000`; from Task 3 on it comes from the guest arena (`0x10000000`–`0x30000000` in jsrf.exe). The exception stays the guest thread stacks (`xplat_thread_create`), which M4b does not move (M4b-R2).
  - `xdsound`'s API lock and `rhi`'s `FrameQueue` lock are leaves. The vblank callback runs at DISPATCH_LEVEL and must not wait. A thread may suspend itself; suspending another running thread stays `STATUS_NOT_IMPLEMENTED` (spec M3a-R4), in both modes.
- **Normal mode is unchanged.** Every deterministic behaviour sits behind a guard at its call site: `if (k.clock)` (the virtual clock exists only in deterministic mode), `if (k.token)` / `token_` (the run token), `if (o.deterministic)` in the host, or a null `xd3d8::Services::frame_presented`. Normal-mode code keeps its lines; the only refactors this plan allows in normal paths move existing lines verbatim into a helper that both paths call, and each is named in the task (rulings R12, R13). The guest arena (Task 3) is the one intended normal-mode change (M4b-D2: "on in both modes").
- **Values copied verbatim from the spec:**
  - Arena: "512 MB at `0x10000000` (`0x10000000`–`0x30000000`)", reserved "at the very start of `main()`, before logging, SDL and the GPU driver"; "address-ordered first-fit allocator: 64 KB alignment for NtAllocateVirtualMemory reservations (the Xbox granularity), page alignment for Mm* memory"; "the 32 MB low pool at a fixed offset" (offset 0, ruling R1). Fallback: "the host takes any free 512 MB below 2 GB and logs `arena: fixed base unavailable, lockstep disabled`; `--deterministic` then refuses to start (exit code 1)".
  - Epoch: "2001-11-15 00:00 UTC", which is `126502560000000000` in Xbox system time (100 ns units since 1601-01-01: 11641 days after 1970-01-01 is 1,005,782,400 s, plus `kUnixEpochIn100ns` = 116444736000000000).
  - QPC: "same 733,333,333 Hz scale". The clock moves "only (a) when no guest thread is runnable, to the earliest pending deadline (a discrete-event model), and (b) by a fixed 1 µs on every QPC or interrupt-time read"; `KeStallExecutionProcessor` "advances the clock by the stall". "The host timer/DPC thread is not started in deterministic mode." (Nor the 1 ms KeTickCount thread: "KeTickCount (written when the clock moves; no 1 ms thread)".)
  - Hash regions: "`game_globals` = 0x1EB760–0x25B760 (game `.data`/`.bss` below the CRI/D3D/DSOUND globals) minus 0x251D40 (debug object count); `game_object` = the 0x8840 bytes at `*(0x22FCE0)` minus the profiling words +0x7C…+0x84 and +0x87B8…+0x87C4; `heap` = every committed page of every NtAllocateVirtualMemory reservation, in address order. Never hashed: the low pool (it holds host pointers), Mm* memory (D3D and DSOUND resources), stacks, and the CRI/D3D/DSOUND globals above 0x25B760. Each log line is `frame <n> tick <game tick> <region>=<64-bit hash> ...`, the game tick being `*(*(0x22FCE0) + 0x87E0)`." (Byte ranges: amendment A4.) Widening candidate: `0x1EB760–0x27E074`.
  - Log lines: `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]`; `lockstep: token held by thread <id> for 10 s at EIP <addr> [<symbol>]`; `lockstep: deadlock` (followed by every thread's state); `lockstep: cold Z: cache, this run is not comparable`; `arena: fixed base unavailable, lockstep disabled`; `tools/lockstep_diff.py`: `first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>` (exit 1 if they differ, 0 if equal).
  - Header: `# jsrf-lockstep 1` then `# xbe-sha1 <40 hex> arena 0x10000000 mode deterministic epoch 2001-11-15T00:00:00Z zcache warm`.
  - Exit codes: **3** diverged (`--hash-compare`), **4** lockstep hang or deadlock (watchdog, deadlock); unchanged: 0 (guest stopped, window closed, run-for elapsed), 1 (refused to start, renderer failure), 2 (command-line error), `0x7A` (trap).
- Build output is warning-free (`/W4 /permissive-`) on `win-x86-debug` and `win-x64-debug`, and every test passes on both. Always build through `scripts/build.ps1`, each preset in its own PowerShell process:
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
  ```
  ```powershell
  & "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
  ```
  `-NoTest` builds without running ctest. The unit-test binary is `build\<preset>\tests\jsrf_tests.exe` (doctest: `--test-case="<pattern>"`); the integration binary is `build\win-x86-debug\tests\jsrf_integration_tests.exe` (x86 only). A single ctest: `ctest --test-dir "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug" -R <name> --output-on-failure` (run it inside the developer shell `build.ps1` set up, or after a `build.ps1` run in the same process).
- Test first: write the failing test, run it and see it fail (an undeclared function counts), implement, see it pass. Tests check real behaviour with expected values computed by hand (the hash vectors were computed with an independent Python model, shown in Task 7). Every structure the guest sees keeps its `static_assert`s; this plan adds no new guest-visible structure (the arena answers through the existing `MEMORY_BASIC_INFORMATION`).
- Unit tests of deterministic kernels set `Config::paced = false` (the fixture does it), so no test sleeps for pacing.
- Readability (AGENTS.md rules 1–2): descriptive names, small functions, one responsibility per file. Comment anything non-obvious and cite its source: the spec decision (`M4b-D5`), the survey section (`survey §9`), the Ghidra address.
- Ghidra is **read-only** in this plan: `decompile_function`, `get_xrefs_to`, `get_xrefs_from`, `read_memory`, `get_assembly_context`. Never `disassemble_bytes`, never create functions or labels, rename, retype, or `save_program`. No generated `symbols/*.csv` changes; the one new symbols file, `symbols/game_patches.csv`, is hand-written (like `redirect_overrides.csv`) and checked by `tools/validate_symbols.py`.
- Never commit game data: the XBE, ISO, extracted media, saves, screenshots, frame dumps (`--dump-dir` must be outside the repository) and frame-probe images. `symbols/` holds only addresses, names and short byte sequences (AGENTS rule 3). Hash logs hold only hashes but are still written to the temp folder by tests, never committed.
- Boots: each gets a fresh, unique `--userdata` temp folder (or, in Task 8, a fresh copy of the warm snapshot), deleted afterwards.
- `README.md` stays current (AGENTS.md rule 6): every task that adds an option, an exit code or a log line a user relies on updates it in the same commit; Task 9 finishes the documentation.
- Line endings are LF. Commit with `git -c user.email="jaylon@kobo.io" commit`, ending the message with `Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>` (for example `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`). Add files by path; never `git add -A`; never add anything under `.claude/` or `.codex/` except their `agents/` folders, and never `.superpowers/`.

## Plan rulings

- **R1: The low pool is the arena's first 32 MB** (`[base, base + 32 MB)`, committed read/write/execute at kernel creation), and NtAllocateVirtualMemory and Mm* memory share the rest, first fit. — Spec "the 32 MB low pool at a fixed offset"; offset 0 is the simplest fixed offset, and a shared first-fit region wastes nothing between two fixed halves.
- **R2: `GuestArena` does its own OS calls** (`xplat_vm_commit`, `xplat_vm_decommit`, `xplat_vm_protect` on sub-ranges of the one big reservation) and keeps per-page bookkeeping (reserved, or committed with an `XPLAT_VM_*` protection) for every block. Queries and the hash's committed runs read only the bookkeeping. — M4b-D2 requires answers "from the arena's own bookkeeping, not from VirtualQuery"; one owner for both the OS state and its mirror keeps them from drifting.
- **R3: The run token is guarded by the dispatcher lock, and only guest threads take part.** Participants are the threads the kernel starts (the entry thread and every `PsCreateSystemThreadEx` thread). Adopted host threads (a test's main thread; `current_thread()` adopts any host thread that calls in) are *outside*: they never hold the token, their waits run the normal-mode path on host time, and their signals ready participants like any other. — The token changes hands exactly where the dispatcher already holds its lock (waits, signals, start gate, suspend, exit), and a parked thread sleeps on its own `ThreadContext::wake` with that lock, as `sleep_locked` does today. Outside threads let unit tests drive and observe deterministic kernels without being scheduled.
- **R4: Priority is `ThreadContext::base_priority`** (the `KeSetBasePriorityThread` increment, which XAPI's SetThreadPriority 0x00147CC0 maps 15 → 16 and −15 → −16). A change takes effect at the next scheduling decision; changing another thread's priority is not a preemption point. Ties: earlier ready order first, then lower kernel thread id. — Spec M4b-D5; NT also preempts on a priority change, but no M4b scenario needs it, and every readying path already has its point (A6).
- **R5: The CRI handshake replacement (0x0013B110) retries with 100 µs kernel delays.** It keeps the original's loop (raise the server to the lock priority, resume it, test `[0x25EFA4]`), its 200,000,000-round bound and its error call, and inserts `KeDelayExecutionThread(-1000)` (100 µs virtual) between rounds. — M4b-D6 "blocks in the kernel until the server thread clears the flag": a kernel delay is a blocking point the token passes at, and it is deterministic. With A6 the boosted server usually preempts the caller at the end of `NtResumeThread`, so the first test of the flag succeeds and no delay happens. **Task 6 fix round 1:** when the flag is still set after the resume, each round first makes a zero-length `KeDelayExecutionThread` (A13: it hands the token to the best ready thread of equal or higher priority, which is the server at the lock priority) and uses the 100 µs delay only if the flag is still set after that; the replacement returns the last `SetThreadPriority` result in EAX as the original does. Residual deviations from the Xbox's spin: (1) during the 100 µs fallback a ready thread of *lower* priority than the caller may run, which the original's spin (preemptive scheduling) would also allow only by time slice, so the interleaving can differ; (2) a server that never answers takes far longer in virtual time than the Xbox's spin (200,000,000 rounds of 100 µs = 20,000 virtual seconds, against a few seconds of CPU spin) before CRI's error report. Neither occurs in a normal boot (the server answers at the zero-length hand-off).
- **R6: The CRI glue replacements call the game's own XAPI functions** (`GetThreadPriority` 0x00147D12, `SetThreadPriority` 0x00147CC0, `ResumeThread` 0x00147DD2, CRI's error report 0x00141BF0) through a `CriGlueServices` table, and reach CRI's globals through it too (identity in jsrf.exe, a buffer in unit tests). — The replacements then differ from the originals only by the dropped `ResumeThread`/`SuspendThread` of the idle-counter thread (and the delay of R5), and they are unit-testable with fakes.
- **R7: The hash** (`host/lockstep/hasher/`): state starts at `0x9E3779B97F4A7C15`; each little-endian 8-byte word `w` does `h = rotl64(h ^ (w * 0x87C37B91114253D5), 31) * 0x4CF5AD432745937F` (a last partial word is zero-padded); `finish()` XORs in 8 × the number of words and applies MurmurHash3's `fmix64`. A region hashes, for each of its runs in address order, the run's guest address and size as two words and then its bytes, with excluded ranges read as zero. — Word-at-a-time, simple to state, independent of alignment; including the addresses makes a moved block a difference. Test vectors come from an independent Python model (Task 7).
- **R8: The frame hook order** in `Swap` (game thread, after `frames_presented` is counted and the frame is handed over, before the vblank wait): apply the pokes due at this frame, hash the three regions, write the log line, write the dump if this is the dump frame, then compare and stop with exit code 3 on a divergence. — "writes one guest dword just before that frame's hash" (M4b-D11); dumping before the compare lets the poke run of criterion 3 dump its own diverging frame.
- **R9: While `*(0x22FCE0)` is 0** (before the game object exists), `game_object` has no runs (its hash is the empty hash `9ca066f1a4ab2eea`) and the tick is 0. — The first frames are presented before the main game object is created; a fixed value keeps those lines comparable.
- **R10: `--run-for` in deterministic mode counts virtual seconds since the kernel was created** (the render loop reads `Kernel::virtual_time_ns()`); frame probes already count presented frames (`FrameList::frame_number()` is the guest-side Swap count), so they need no change. — Spec M4b-D3; in unpaced mode host time says nothing about how far the game got.
- **R11: The watchdog lives in the host** (`host/lockstep/watchdog.*`): it polls `Kernel::lockstep_progress()` every 250 ms, samples the holder's EIP with the new `xplat_thread_sample_pc` (per-OS), names it with `SymbolDb::describe`, logs the spec line and ends the process with exit code 4. — It needs the symbol table and the host's exit path; the kernel only exposes an atomic progress counter, the holder's id and its host thread id.
- **R12: `Dispatcher::wait`'s "are the objects signaled" block moves verbatim into `satisfy_locked()`**, which the normal path and the new deterministic path both call. — The deterministic path needs exactly the same consume rules; a copy would let the two drift.
- **R13: `NtSetEvent`'s body moves verbatim into `detail::set_event_by_handle()`**, which `complete_io` calls instead of the exported `NtSetEvent`. — The exported function gets the preemption point (A6); `complete_io` runs under the file object's host lock (`io_file.cpp`, `std::lock_guard guard(f->lock)`), where yielding the token would let the next holder block on that lock forever.
- **R14: The warm-cache rule** (`zcache warm`): some `<userdata>/cache/<n>` (n = 3, 4, 5) holds the marker file survey §8.4 names, and no file under `<userdata>/cache/` ends in `~` (the boot-time copy writes `<name>~` and renames it, M4 survey §2 correction). Until Task 1 says otherwise the marker is `Media/Stage/Stg00_.bin`, the stage file the boot-time copy writes. — The spec says "from the cache partition's flag file"; Task 1 measures what the copy writes last and whether a flag file exists.
- **R15: The hash log is flushed after every line**, and the reader ignores an incomplete last line. — jsrf.exe ends through `ExitProcess`, which skips the CRT's stream flush; a line per frame costs nothing next to hashing tens of MB.
- **R16: Task 5 (the run token) is the kernel only; the watchdog moves to Task 6** with the rest of the host wiring (spec §7 puts both in item 5). — The watchdog is host code (R11) whose first real check is the first deterministic boot, which Task 6 makes; Task 5 stays a pure kernel change with kernel tests.

### Pre-flight rulings

From the SDD pre-flight review (`.superpowers/sdd/2026-10-05-m4b-lockstep/preflight.md`), all accepted by the controller and applied in the tasks below.

- P1 (F1): an exiting thread frees its pool blocks before anyone else runs. `exit_locked` is split: `exit_choose_locked(t)` (token unheld, `handing_over_` set, due timers/DPCs run on `t`, the clock moves until a thread is ready), then `finish_guest_thread` unbinds and destroys the context, then `exit_hand_on_locked()` picks `best_ready_locked()` again and hands on or goes idle, then `guest_thread_exited()`. Test: the next holder's first `ExAllocatePool(sizeof(ThreadContext))` reuses the exited thread's context block, 50 runs (Task 5).
- P2 (F2): Task 2 records whether ECX/EDX are live after the CALL at 0x13F36 (`get_assembly_context`, `MOV,CMP,CALL`); if so `vblank_counter_read` is installed through a register-saving naked thunk. The replacement returns the counter at once when the virtual clock moved since its last return, and waits for the next field only on a call with the clock unchanged; `CriGlueServices::virtual_now_ns` (`xkrnl::virtual_clock_now_ns`) and two test cases (Tasks 2, 4, 6; A1).
- P3 (F3): `frame_regions` gives `heap` the game object's two exclusion ranges; the region test checks that a Tps change leaves the heap hash unchanged and that `run_bytes` zeroes it (Task 7; A4).
- P4 (F4): the frame-dump test builds its expected `map.txt` line from `kGameGlobalsBegin`/`kGameGlobalsEnd`, so the widening needs no further test edit (Tasks 7, 8).
- P5 (F5): at IRQL >= DISPATCH_LEVEL a zero-length delay is a poll; below it `wait_with_token` runs `timers.service` before `yield_locked`; yield and preemption hand-offs do not increment `progress_` (`hand_to_locked(next, counts_as_progress)`); tests for the DISPATCH_LEVEL poll and the DPC seen by a `Sleep(0)` poll (Task 5; A2, A13).
- P6 (F6): `go_idle_locked` lets go of the dispatcher lock around the deadlock log line and `lockstep_failed`, and takes it again (Task 5; A11).
- P7 (F7): `TimerQueue::has_queued_dpcs()`; `wait_for_ready_locked` services again while a DPC is queued and only then decides on idle (Tasks 4, 5).
- P8 (F8): the explicit-base test uses `arena.base() - 0x10000` when `arena.base() >= 0x20000`, else the address past the end; no REQUIRE (Task 3).
- P9 (F9): `kOwnArenaBytes` is 96 MB (Task 3; A7).
- P10 (F10): the leftover check is `grep -rn "k\.pages\|state()\.pages\|PageAllocations" libs host tests` (Task 3).
- P11 (F11): `committed_runs` returns only committed pages with `XPLAT_VM_READ`; a NOACCESS page splits a run; a unit case (Task 3; A4).
- P12 (F12): A8 states the narrowing: `--poke` writes only inside the mapped XBE image 0x00011000-0x00289000 (Task 7).
- P13 (F13): Task 8 Step 5 corrects M4b-D8's "Task 7 tries widening" to "§7 item 8 (plan Task 8)".
- P14 (F14): Task 1's §8.2 no longer claims Task 5's tests mirror the CRI threads; the file-structure table no longer lists `tests/xapi/test_time.cpp` and names the tasks that touch `test_symbol_db.cpp` and `test_input_sources.cpp`.
- P15 (F15): Task 1's instrumentation logs and §8.1 lists every explicit-base reservation address; Task 3 stops and reports if one lies outside 0x10000000-0x30000000 (A7).
- P16 (F16): the deadlock test sets `g_event` from a scope guard on every path and uses only CHECKs before the release (Task 5).
- P17 (F17): `KeStallExecutionProcessor` moves the clock only for the token holder; any other thread returns at once (Task 5; A5).
- P18 (F18): `header.cpp` formats the arena base with `symbols::hex8` (Task 7).
- P19 (F19): `signaled_locked` and `ready_timed_out_locked` ready every thread first and then hand an idle token to `best_ready_locked()` (`make_ready_locked(..., hand_idle = false)`, `hand_idle_token_locked()`) (Task 5).
- P20 (F20): `run_queued_dpcs` lowers to the IRQL that `raise_irql` returned, not to PASSIVE_LEVEL (Task 4).

## Task overview

| # | Task | Deliverable |
|---|---|---|
| 1 | Measure memory, threads, run times and the warm cache | survey §8 (no code committed) |
| 2 | Ghidra: the glue sites, their callees, the RDTSC sites and the hash exclusions | survey §9 (no code); amendments A1, A4 in the spec |
| 3 | The guest arena, always on | `GuestArena`; mm.cpp, low pool and `NtQueryVirtualMemory` on it; `xplat_vm_reserve_fixed`; the reservation first thing in `main()`; `arena:` log lines |
| 4 | The virtual clock and the time-source switch | `VirtualClock`; every guest time source reads it in deterministic mode; timer service on demand; epoch file times |
| 5 | The run token | `RunToken` in the dispatcher, timers, thread start, suspend, resume and exit; deadlock report; deterministic interleaving proved by tests |
| 6 | Deterministic mode in the host: options, CRI glue, watchdog | `--deterministic`, `--unpaced`; `symbols/game_patches.csv` and the four replacements; the watchdog; a deterministic boot reaches the garage |
| 7 | Hashes, the hash log, poke, dump and `lockstep_diff.py` | `--hash-log`, `--hash-compare`, `--poke`, `--dump-frame`/`--dump-dir`; the header; exit code 3 |
| 8 | The lockstep integration test and the widening attempt | `integration_lockstep` (criteria 1, 2, 3, 5); `game_globals` widened if the runs still agree |
| 9 | Documentation | README, AGENTS, umbrella and M4b spec status, amendments checked |

## File structure

```
libs/xplat/include/xplat/xplat.h               + xplat_vm_reserve_fixed (Task 3), xplat_thread_sample_pc (Task 6)
libs/xplat/src/win32/vm.cpp                    xplat_vm_reserve_fixed (Task 3)
libs/xplat/src/win32/thread_sample.cpp         NEW (Task 6); libs/xplat/src/posix/thread_sample.cpp NEW stub (Task 6)
libs/xkrnl/include/xkrnl/kernel.h              Config::arena/deterministic/paced, HostHooks::lockstep_failed, MemoryRun,
                                               LockstepProgress, Kernel::committed_virtual_memory/virtual_time_ns/
                                               lockstep_progress, read_virtual_clock_ns (Tasks 3-5)
libs/xkrnl/src/arena.{h,cpp}                   NEW: GuestArena, ArenaReservation (Task 3)
libs/xkrnl/src/mm.{h,cpp}                      on the arena; PageAllocations removed (Task 3)
libs/xkrnl/src/low_pool.{h,cpp}                + constructor over an external region (Task 3)
libs/xkrnl/src/kernel_state.h, kernel.cpp      arena, pool carve-out, clock, token, start_services skip (Tasks 3-5)
libs/xkrnl/src/virtual_clock.{h,cpp}           NEW (Task 4)
libs/xkrnl/src/time_util.h, ke_time.cpp        system time / timeouts / KeStall / KeQueryInterruptTime switch (Task 4-5)
libs/xkrnl/src/ke_timer_dpc.{h,cpp}            earliest_due_100ns, service (Task 4)
libs/xkrnl/src/io_file.{h,cpp}, io_directory.cpp, io_info.cpp   file_time (Task 4); set_event_by_handle (Task 5)
libs/xkrnl/src/run_token.{h,cpp}               NEW (Task 5)
libs/xkrnl/src/ke_dispatcher.{h,cpp}           token path, satisfy_locked, park_locked, preemption points (Task 5)
libs/xkrnl/src/thread_context.h                + TokenSlot member (Task 5)
libs/xkrnl/src/ps_thread.cpp                   start gate, create, suspend, resume, exit with the token (Task 5)
libs/xkrnl/src/rtl_critical_section.cpp        preemption point in RtlLeaveCriticalSection (Task 5)
libs/xapi/src/time.cpp                         QPC on the virtual clock (Task 4; tested in tests/xkrnl/test_virtual_clock.cpp)
libs/xd3d8/include/xd3d8/xd3d8.h, src/present.cpp   Services::frame_presented, called by Swap (Task 7)
host/guest_arena.{h,cpp}                       NEW: reserve_guest_arena (Task 3)
host/main.cpp, host/boot.{h,cpp}               arena first; deterministic setup; lockstep wiring (Tasks 3, 6, 7)
host/cli.{h,cpp}                               --deterministic, --unpaced (Task 6); hash/poke/dump options (Task 7)
host/render_loop.{h,cpp}                       RenderLoopHooks::deadline_now_ns (Task 6)
host/symbols/symbol_db.{h,cpp}                 game_patches.csv rows (Task 6)
host/lockstep/cri_glue.{h,cpp}                 NEW: the four deterministic replacements (Task 6)
host/lockstep/game_patches.{h,cpp}             NEW: byte-checked JMP patches from game_patches.csv (Task 6)
host/lockstep/watchdog.{h,cpp}                 NEW (Task 6)
host/lockstep/hasher/{CMakeLists.txt,hasher.h,hasher.cpp}   NEW: optimised in every configuration (Task 7)
host/lockstep/regions.{h,cpp}                  NEW: the three regions, the tick (Task 7)
host/lockstep/hash_log.{h,cpp}                 NEW: header, frame lines, writer, reader, comparer (Task 7)
host/lockstep/frame_dump.{h,cpp}, poke.{h,cpp}, zcache.{h,cpp}, frame_lockstep.{h,cpp}   NEW (Task 7)
host/input/recording_input.{h,cpp}             optional preamble (Task 7)
symbols/game_patches.csv                       NEW, hand-written (Task 6); tools/validate_symbols.py checks it (Task 6)
tools/lockstep_diff.py, tools/test_lockstep_diff.py   NEW (Task 7)
tests/xkrnl/test_arena.cpp, test_virtual_clock.cpp, test_run_token.cpp   NEW (Tasks 3-5); kernel_fixture.h (Task 4)
tests/xkrnl/test_memory.cpp                    arena cases (Task 3)
tests/xplat/test_xplat.cpp                     reserve_fixed, thread_sample_pc (Tasks 3, 6)
tests/xd3d8/test_present.cpp                   frame_presented (Task 7)
tests/host/test_cri_glue.cpp, test_game_patches.cpp, test_lockstep_watchdog.cpp   NEW (Task 6)
tests/host/test_lockstep_hash.cpp, test_lockstep_log.cpp, test_frame_lockstep.cpp  NEW (Task 7)
tests/host/test_log_cli.cpp (Tasks 6-7), test_render_loop.cpp (Task 6), test_symbol_db.cpp (Task 6), test_input_sources.cpp (Task 7)
tests/probes/arena_probe.cpp                   NEW: the fixed base in a fresh process (Task 3)
tests/integration/test_lockstep.cpp            NEW (Task 8); integration_helpers.h + stage-marker helpers (Task 8)
tests/CMakeLists.txt, CMakeLists.txt (root)    new sources, ctests arena_fixed_base, lockstep_diff, integration_lockstep
docs/superpowers/notes/2026-10-05-m4b-survey.md   §8 (Task 1), §9 (Task 2), §10 (Task 8)
```

---
### Task 1: Measure memory, threads, run times and the warm cache (survey §8)

Spec §7 item 1, M4b-D2 ("Task 1 measures the high-water mark"), M4b-D9 (warm cache); survey §1.2, §5; ruling R14. Measurement only: the instrumentation is temporary and is reverted before the commit; only the survey changes.

**Files:**
- Temporary (reverted before the commit): `libs/xkrnl/src/mm.cpp`, `libs/xd3d8/src/present.cpp`
- Modify (committed): `docs/superpowers/notes/2026-10-05-m4b-survey.md` (new §8)

**Interfaces:**
- Consumes: the M4a host (`--input-script`, `--run-for`, `--hidden-window`), `tests/integration/inputs/new_game.txt`.
- Produces: survey §8, which later tasks cite by subsection:
  - §8.1 memory: peak reserved and peak committed bytes (all guest reservations; NtAllocateVirtualMemory alone; Mm* alone), the largest single request, the number of reservations, the number of explicit-base `MEM_RESERVE` calls and each of their addresses (pre-flight P15); a verdict that 512 MB holds it (Task 3).
  - §8.2 threads: every `thread <n> created` line (id, start routine, suspended or not) on the way to the garage, with the priority each gets.
  - §8.3 timing: host seconds from the entry thread to frames 1000, 2500 and 4000 in a normal debug run; the frame at which the stage marker appears (Task 8 sizes `--run-for` and the TIMEOUT from it).
  - §8.4 warm cache: the files under `<userdata>/cache/` after a cold run, the last file the copy writes, whether a warm second boot writes any cache file, and the marker for ruling R14 (Task 7's `kWarmCacheMarker`), plus how long a warm-up boot must run.
  - §8.5 the heap at frames 1000, 2500 and 4000: committed NtAllocateVirtualMemory bytes (the `heap` region's size, for the hash cost in Task 7).
  - §8.6 `game+0x94`: whether the main loop's mode 1 (amendment A1) occurs on the way to the garage, and at which frames.

- [ ] **Step 1: Add the memory instrumentation (temporary)**

In `libs/xkrnl/src/mm.cpp`, inside `namespace xkrnl::detail { namespace {`, after `decommit_pages`, add (and `#include <algorithm>`, `<map>`, `<mutex>` at the top):

```cpp
// TEMPORARY (M4b plan Task 1): what the guest arena must hold. Reverted before the commit.
namespace measure {
std::mutex lock;
std::map<uintptr_t, std::pair<size_t, char>> live;   // reservation base -> (bytes, 'V' NtAllocate / 'M' Mm*)
size_t peak_reserved = 0, peak_committed = 0, largest = 0, reservations = 0, explicit_base = 0;

size_t committed_in(uintptr_t base) {
    size_t total = 0;
    xplat_vm_region r{};
    auto* p = reinterpret_cast<uint8_t*>(base);
    size_t offset = 0;
    while (xplat_vm_query(p + offset, &r) && r.state != XPLAT_VM_FREE && r.allocation_base == p) {
        if (r.state == XPLAT_VM_COMMITTED) total += r.size;
        offset += r.size;
    }
    return total;
}

// Logs a line whenever reserved or committed bytes reach a new peak by at least 1 MB.
void report(const char* why) {
    std::lock_guard<std::mutex> guard(lock);
    size_t reserved = 0, committed = 0, v_reserved = 0, v_committed = 0, m_committed = 0;
    for (const auto& [base, entry] : live) {
        const size_t c = committed_in(base);
        reserved += entry.first;
        committed += c;
        if (entry.second == 'V') {
            v_reserved += entry.first;
            v_committed += c;
        } else {
            m_committed += c;
        }
    }
    if (reserved < peak_reserved + (1u << 20) && committed < peak_committed + (1u << 20)) return;
    peak_reserved = std::max(peak_reserved, reserved);
    peak_committed = std::max(peak_committed, committed);
    log(LogLevel::Info,
        "measure: %s: reserved %zu KB (Nt %zu KB), committed %zu KB (Nt %zu KB, Mm %zu KB), largest %zu KB, "
        "%zu reservations, %zu explicit-base", why, reserved >> 10, v_reserved >> 10, committed >> 10,
        v_committed >> 10, m_committed >> 10, largest >> 10, reservations, explicit_base);
}

void reserved(uintptr_t base, size_t bytes, char kind, bool explicit_base_given) {
    {
        std::lock_guard<std::mutex> guard(lock);
        live[base] = {bytes, kind};
        largest = std::max(largest, bytes);
        ++reservations;
        if (explicit_base_given) ++explicit_base;
    }
    // Pre-flight P15: every explicit base, so Task 3 can check that each lies inside the arena's range.
    if (explicit_base_given) log(LogLevel::Info, "measure: explicit-base reservation at 0x%08X, %zu KB", unsigned(base), bytes >> 10);
    report("reserve");
}

void released(uintptr_t base) {
    std::lock_guard<std::mutex> guard(lock);
    live.erase(base);
}
}  // namespace measure
```

Then call it:
- `PageAllocations::allocate`, after the `sizes_[p] = length;` block: `measure::reserved(uintptr_t(p), length, 'M', false);`
- `PageAllocations::free`, before `xplat_vm_release(p);`: `measure::released(uintptr_t(p));`
- `NtAllocateVirtualMemory`, reserve branch, just before `base = uintptr_t(reserved);`: `detail::measure::reserved(uintptr_t(reserved), length, 'V', base != 0);`; commit-only branch, before `base = start;`: `detail::measure::report("commit");`
- `NtFreeVirtualMemory`, just before `if (!xplat_vm_release(*BaseAddress))`: `detail::measure::released(uintptr_t(*BaseAddress));`

- [ ] **Step 2: Add the frame instrumentation (temporary)**

In `libs/xd3d8/src/present.cpp`, in `D3DDevice_Swap` right after `++d.frames_presented;`:

```cpp
    // TEMPORARY (M4b plan Task 1): frame marks for the memory lines, and the main loop's pacing mode game+0x94
    // (amendment A1; the game object is *(0x0022FCE0)). Reverted before the commit.
    {
        const unsigned long long n = d.frames_presented;
        if (n == 1000 || n == 2500 || n == 4000) xkrnl::log(xkrnl::LogLevel::Info, "measure: frame %llu", n);
        const uint32_t game = *reinterpret_cast<const uint32_t*>(uintptr_t(0x0022FCE0));
        static int mode_lines = 0;
        if (game != 0 && mode_lines < 20) {
            const uint32_t mode = *reinterpret_cast<const uint32_t*>(uintptr_t(game + 0x94));
            if (mode != 0) {
                ++mode_lines;
                xkrnl::log(xkrnl::LogLevel::Info, "measure: game+0x94 = %u at frame %llu", mode, n);
            }
        }
    }
```

- [ ] **Step 3: Build and run a cold and a warm boot**

Build `win-x86-debug` with `-NoTest`, then in PowerShell (the userdata folder is kept until Step 5):

```powershell
$exe = "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe"
$xbe = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
$script = "C:\Users\jaylo\JSRF Decompilation\tests\integration\inputs\new_game.txt"
$u = Join-Path $env:TEMP ("jsrf_m4b_t1_" + [guid]::NewGuid())
& $exe --xbe $xbe --userdata $u --hidden-window --run-for 80 --input-script $script --log "$env:TEMP\jsrf_m4b_t1_cold.log"; "cold exit=$LASTEXITCODE"
Get-ChildItem -Recurse -File "$u\cache" | Sort-Object LastWriteTime | Select-Object LastWriteTime, Length, FullName | Out-File "$env:TEMP\jsrf_m4b_t1_cache_cold.txt"
& $exe --xbe $xbe --userdata $u --hidden-window --run-for 80 --input-script $script --log "$env:TEMP\jsrf_m4b_t1_warm.log"; "warm exit=$LASTEXITCODE"
Get-ChildItem -Recurse -File "$u\cache" | Sort-Object LastWriteTime | Select-Object LastWriteTime, Length, FullName | Out-File "$env:TEMP\jsrf_m4b_t1_cache_warm.txt"
Select-String -Path "$env:TEMP\jsrf_m4b_t1_cold.log" -Pattern 'measure:|thread \d+ created|calling XBE entry|frame (1000|2500|4000):|g_park|TRAP|CRASH'
Select-String -Path "$env:TEMP\jsrf_m4b_t1_warm.log" -Pattern '~|Partition[345]' | Select-Object -First 60
```

Expected: both `exit=0`, no `TRAP` or `CRASH`, a `g_park` open in both logs (the stage marker of M4a).

- [ ] **Step 4: Write survey §8**

From the cold log:
- §8.1: the last `measure:` line before `measure: frame 4000` gives the peaks; write them with the largest request and both counts, and list every `measure: explicit-base reservation at ...` address (pre-flight P15). Verdict: the 480 MB of the arena outside the pool must exceed the peak reserved bytes with room to spare for the first-run copy's churn (survey §1.2). If the peak reserved is above 240 MB, say so prominently: Task 3's `arena:` lines then show it on every run.
- §8.2: the `thread <n> created` lines in order, with what each is (survey §5); the priorities from survey §9 (Task 2): idle counter 2, vsync threads 1, server −15 (stored as −16, ruling R4).
- §8.3: the log time (ms) of `calling XBE entry point`, `measure: frame 1000/2500/4000` and the g_park open, and the frame number at the g_park open (the nearest `frame <n>:` pacing line).
- §8.5: the `Nt ... committed` value of the last `measure:` line before each frame mark.
- §8.6: every `measure: game+0x94` line, or "none on the way to the garage". (Either way Task 6 replaces 0x15FA10, amendment A1; this records whether the boot exercises it.)

From the two cache listings and the warm log:
- §8.4: the cache folder the game used (3, 4 or 5), the cold listing's newest file (the last one the copy wrote) and its time after the boot started, whether any file ends in `~` after the cold run, and whether the warm log shows any write or `~` file on a cache partition. If the warm run writes nothing to the cache and the cold run's newest file is `Media\Stage\Stg00_.bin` or was written before it, keep ruling R14's marker `Media/Stage/Stg00_.bin`; otherwise name the newest file of the cold listing as the marker. Write the warm-up length Task 8 uses: the newest file's time after the boot start plus 10 s, rounded up to 5 s (at least 60 s).

Write each number with the log line it came from.

- [ ] **Step 5: Revert the instrumentation and commit the survey**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git checkout -- libs/xkrnl/src/mm.cpp libs/xd3d8/src/present.cpp
git status --short
```
Expected: only `docs/superpowers/notes/2026-10-05-m4b-survey.md` is modified. Delete `$u` and the temp logs.

```bash
git add docs/superpowers/notes/2026-10-05-m4b-survey.md
git -c user.email="jaylon@kobo.io" commit -m "M4b survey section 8: arena high-water mark, threads, run times and the warm Z: cache, measured" -m "Temporary instrumentation in mm.cpp and present.cpp (reverted) logged guest reservations and commits, frame marks and game+0x94 on a cold and a warm new_game.txt boot." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 2: Ghidra — the glue sites, their callees, the RDTSC sites and the hash exclusions (survey §9)

Spec §7 item 2, M4b-D6, M4b-D8; amendments A1, A4. Read-only Ghidra (Global Constraints). The CRI sites `0x0013B0A0`, `0x0013B0E0`, `0x0013B110` and `0x0013B180` are **not functions in Ghidra** (they are labels referenced as data from `0x0013B330`), so `decompile_function` cannot be used on them: read their bytes with `read_memory`, decode them by hand against the listings below (a CALL's target is the address after the 5-byte instruction plus the little-endian rel32, for example `0x0013B0B1 + 0x0000CC61 = 0x00147D12`), and use `get_xrefs_to` / `get_assembly_context` for their references. The plan's author read these bytes while writing the plan; this task verifies every one and records the evidence. A mismatch with a listing below means a wrong plan: stop and report it.

**Files:**
- Modify: `docs/superpowers/notes/2026-10-05-m4b-survey.md` (new §9), `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (amendments A1, A4 into M4b-D6 and M4b-D8)

**Interfaces:**
- Consumes: the Ghidra project `/JSRF.XBOX` through the MCP server.
- Produces: survey §9, cited by Tasks 6 and 7:
  - §9.1 the four glue sites: address, bytes, decoded instructions, the leading bytes for `symbols/game_patches.csv`, the replacement's behaviour, the calling convention;
  - §9.2 the callees and their `RET n`: `SetThreadPriority` 0x00147CC0 `RET 8`, `GetThreadPriority` 0x00147D12 `RET 4`, `ResumeThread` 0x00147DD2 `RET 4`, `SuspendThread` 0x00147DAC `RET 4`, the error report 0x00141BF0 cdecl;
  - §9.3 the RDTSC sites and the verdict that none reaches the game's logic;
  - §9.4 the game object pointer, the tick and the hash exclusions as byte ranges (A4).

- [ ] **Step 1: The CRI lock hooks**

`mcp__ghidra__read_memory` address `0x0013B0A0`, length `0x62`. Expected raw hex: `a1a0ef250085c0752a566afee861cc00008bf0a18cef2500506afee800cc00008b0de0d02700518935f8d02700e800cd00005eff05a0ef2500c3909090909090ff0da0ef25007519a1e0d0270050e8b9cc00008b0df8d02700516afee8bfcb0000c3`, which decodes to:

```
0x13B0A0  A1 A0EF2500        MOV EAX,[0x0025EFA0]          ; lock depth
0x13B0A5  85 C0              TEST EAX,EAX
0x13B0A7  75 2A              JNZ 0x0013B0D3                ; nested: only count
0x13B0A9  56                 PUSH ESI
0x13B0AA  6A FE              PUSH -2                       ; the current-thread pseudo handle
0x13B0AC  E8 61CC0000        CALL 0x00147D12               ; GetThreadPriority
0x13B0B1  8B F0              MOV ESI,EAX                   ; saved priority
0x13B0B3  A1 8CEF2500        MOV EAX,[0x0025EF8C]          ; the lock priority (15, set by 0x0013B330)
0x13B0B8  50                 PUSH EAX
0x13B0B9  6A FE              PUSH -2
0x13B0BB  E8 00CC0000        CALL 0x00147CC0               ; SetThreadPriority(current, [0x25EF8C])
0x13B0C0  8B0D E0D02700      MOV ECX,[0x0027D0E0]          ; the idle-counter thread's handle
0x13B0C6  51                 PUSH ECX
0x13B0C7  8935 F8D02700      MOV [0x0027D0F8],ESI
0x13B0CD  E8 00CD0000        CALL 0x00147DD2               ; ResumeThread(idle counter)  <- dropped in deterministic mode
0x13B0D2  5E                 POP ESI
0x13B0D3  FF05 A0EF2500      INC dword ptr [0x0025EFA0]
0x13B0D9  C3                 RET
0x13B0DA  90 x6
0x13B0E0  FF0D A0EF2500      DEC dword ptr [0x0025EFA0]    ; unlock
0x13B0E6  75 19              JNZ 0x0013B101
0x13B0E8  A1 E0D02700        MOV EAX,[0x0027D0E0]
0x13B0ED  50                 PUSH EAX
0x13B0EE  E8 B9CC0000        CALL 0x00147DAC               ; SuspendThread(idle counter)  <- dropped in deterministic mode
0x13B0F3  8B0D F8D02700      MOV ECX,[0x0027D0F8]
0x13B0F9  51                 PUSH ECX
0x13B0FA  6A FE              PUSH -2
0x13B0FC  E8 BFCB0000        CALL 0x00147CC0               ; SetThreadPriority(current, saved)
0x13B101  C3                 RET
```

`mcp__ghidra__get_xrefs_to` `0x0013B0A0` → exactly `From 0013b377 in FUN_0013b330 [DATA]`; `0x0013B0E0` → exactly `From 0013b382 in FUN_0013b330 [DATA]`. `mcp__ghidra__decompile_function` `0x0013B330` (a function) → expected: `FUN_00141db0(&LAB_0013b0a0,0); FUN_00141dd0(&LAB_0013b0e0,0);` (CRI's lock and unlock hook registration); `DAT_0025ef8c = 0xf` (lock priority 15); `DAT_0025ef90 = 2` (idle counter); `DAT_0025ef94 = 1` (vsync threads); `DAT_0025ef9c = 0xfffffff1` (−15, server); four `CreateThread(0,0,..., 4 /*CREATE_SUSPENDED*/, ...)` with the idle counter's handle at `0x0027D0E0` and the server's at `0x0027D0E8`; three `xapi__FUN_00147DD2` (ResumeThread) calls, for the two vsync threads and the server only (the idle counter stays suspended); `FUN_00141d60(5,&LAB_0013b110,0)`.

- [ ] **Step 2: The server handshake and the idle counter**

`read_memory` `0x0013B110`, length `0x69`. Expected:

```
0x13B110  56                       PUSH ESI
0x13B111  C705 A4EF2500 01000000   MOV dword ptr [0x0025EFA4],1   ; request pending
0x13B11B  33 F6                    XOR ESI,ESI                    ; round counter
0x13B11D  8D 49 00                 LEA ECX,[ECX]                  ; alignment filler
0x13B120  A1 8CEF2500              MOV EAX,[0x0025EF8C]           ; loop: the lock priority
0x13B125  8B0D E8D02700            MOV ECX,[0x0027D0E8]           ; the server thread's handle
0x13B12B  50 51                    PUSH EAX; PUSH ECX
0x13B12D  E8 8ECB0000              CALL 0x00147CC0                ; SetThreadPriority(server, [0x25EF8C])
0x13B132  8B15 E8D02700            MOV EDX,[0x0027D0E8]
0x13B138  52                       PUSH EDX
0x13B139  E8 94CC0000              CALL 0x00147DD2                ; ResumeThread(server)
0x13B13E  A1 A4EF2500              MOV EAX,[0x0025EFA4]
0x13B143  85 C0                    TEST EAX,EAX
0x13B145  74 09                    JZ 0x0013B150                  ; the server cleared it
0x13B147  46                       INC ESI
0x13B148  81FE 00C2EB0B            CMP ESI,0x0BEBC200             ; 200,000,000
0x13B14E  7C D0                    JL 0x0013B120
0x13B150  81FE 00C2EB0B            CMP ESI,0x0BEBC200
0x13B156  5E                       POP ESI
0x13B157  75 0D                    JNZ 0x0013B166                 ; not exhausted: no error
0x13B159  68 60F01D00              PUSH 0x001DF060                ; the error message
0x13B15E  E8 8D6A0000              CALL 0x00141BF0                ; CRI's error report
0x13B163  83 C4 04                 ADD ESP,4                      ; cdecl: the caller pops
0x13B166  A1 9CEF2500              MOV EAX,[0x0025EF9C]           ; the server's own priority (-15)
0x13B16B  8B0D E8D02700            MOV ECX,[0x0027D0E8]
0x13B171  50 51                    PUSH EAX; PUSH ECX
0x13B173  E8 48CB0000              CALL 0x00147CC0                ; SetThreadPriority(server, [0x25EF9C])
0x13B178  C3                       RET
```

`read_memory` `0x0013B180`, length `0x40`. Expected: `a1c0ef250085c0751b8da42400000000a1a8ef250040a3a8ef2500a1c0ef250085c074ec68010000f0c705c4ef250001000000e896cc0000cc` — `while (![0x25EFC0]) ++[0x25EFA8];`, then `[0x25EFC4] = 1` and an exit call. `get_xrefs_to` `0x0025EFA8` → only `0x0013B190` and `0x0013B196`. `get_xrefs_to` `0x0013B110` → exactly `From 0013b4dc in FUN_0013b330 [DATA]`. `get_xrefs_to` `0x0025EFA4` → `0x0013B111` (WRITE), `0x0013B13E` (READ), `0x0013B2C4` (READ), `0x0013B2CC` (READ), `0x0013B2E2` (WRITE). `get_assembly_context` with `xref_sources` `0x0013B2E2` and `include_patterns` `MOV` → quote the server thread's clearing store.

- [ ] **Step 3: The vblank-counter read (amendment A1) and the game object**

`read_memory` `0x0015FA10`, length `0x18` → expected `a174512600c3` then NOPs, then `0f31c3` at `0x0015FA20`. `decompile_function` `0x0015FA10` → `return DAT_00265174;`. `get_xrefs_to` `0x0015FA10` → exactly `From 00013f36 in FUN_00013a80 [UNCONDITIONAL_CALL]`. `decompile_function` `0x00013A80` (fastcall, `param_1` = the game object) → quote the mode-1 branch `else if (*(int *)(param_1 + 0x94) == 1) { do { iVar1 = FUN_0015fa10(); } while (iVar1 == *(int *)(param_1 + 0x87d0)); ...}` and the last two statements `*(int *)(param_1 + 0x87e0) = *(int *)(param_1 + 0x87e0) + 1;` (the game tick of M4b-D8) and `+0x87e4`. Pre-flight P2 (registers): the original clobbers only EAX, the C++ replacement also ECX and EDX. `get_assembly_context` with `xref_sources` `0x00013F36` and `include_patterns` `MOV,CMP,CALL`: record in §9.1 whether any instruction after the CALL (up to the loop's exit and the next CALL) reads ECX or EDX without loading it first. If none does, the replacement is called directly; if one does, §9.1 says "ECX/EDX live at 0x00013F36" and Task 6 installs it through the register-saving thunk. `get_xrefs_to` `0x00013A80` → `From 00013f99 in FUN_00013f80`; `decompile_function` `0x00013F80` and record what it passes as ECX (expected `*(0x0022FCE0)`, the spec's game object pointer; if it is another global, stop and report: Task 7's `kGameObjectPointer` must come from evidence).

- [ ] **Step 4: The callees' conventions**

`read_memory` `0x00147CC0`, length 82 (functions.csv size): SetThreadPriority must end `5D C2 08 00` at `0x00147D0E` (`RET 8`: stdcall, 2 arguments); its body maps 15 → 16 and −15 → −16 before calling through `[0x001C4068]`. `read_memory` `0x00147D12`, 84: GetThreadPriority ends `5D C2 04 00` (`RET 4`) and maps 16 → 15, −16 → −15. `read_memory` `0x00147DAC`, 38 and `0x00147DD2`, 38: each ends `5D C2 04 00` (`RET 4`); record the thunk slot each calls (`FF 15 <slot>`) and its kernel name from `symbols/kernel_imports.csv` (expected NtSuspendThread for 0x00147DAC, NtResumeThread for 0x00147DD2). `read_memory` `0x00141BF0`, 50 → ends in `C3` (cdecl; 0x0013B163's `ADD ESP,4` confirms).

- [ ] **Step 5: The RDTSC sites**

While writing this plan, a read-only `search_byte_patterns` for `0F 31` found five hits: `0x00145564`, `0x0015FA20`, `0x00193C40`, `0x001A324A`, `0x001B7137`. For each, `read_memory` 16 bytes from 4 bytes before it, and look the address up in `symbols/functions.csv`:
- `0x00145564`: inside XAPI QueryPerformanceCounter (0x00145560, `8B4C24040F31`), which `xapi` replaces (M3a-D6).
- `0x0015FA20`: `0F 31 C3` is a whole function (`RDTSC; RET`), called only from `0x00013B33` (`get_xrefs_to` `0x0015FA20` → `From 00013b33 in FUN_00013a80`). `get_assembly_context` with `xref_sources` `0x00013B33` and `include_patterns` `MOV,PUSH,CALL`: show that EAX/EDX are not read before the next call overwrites them (the decompiler shows `FUN_0015fa20();` with the result dropped).
- `0x00193C40`, `0x001A324A`, `0x001B7137`: name the containing function, say whether it belongs to a replaced library (D3D8, DSOUND: never run) and whether the two bytes even start an instruction (they may be inside an immediate or a displacement).

The §9.3 verdict is "no RDTSC reaches the game's logic", or a list of the sites that do; in the second case stop and report (the spec's time sources T1–T12 would be incomplete).

- [ ] **Step 6: The hash exclusions (amendment A4)**

From the `0x00013A80` decompilation, the debug-overlay branch prints `"Object=%d"` with `DAT_00251d40` and then zeroes it; `"Fps=%d"`, `"Tps=%d"`, `"Tpf=%d"` with `param_1 + 0x7c`, `+ 0x80`, `+ 0x84`; `"Exec =%dus"` with `+0x87b8, +0x87bc`; `"Draw =%dus"` with `+0x87c0, +0x87c4`. Quote it. `get_xrefs_to` `0x00251D40` → list the writers. `decompile_function` `0x000123E0` and `0x00013930` → confirm they write `+0x87B8..+0x87C7` from QPC deltas. Record the byte ranges `[0x00251D40, 0x00251D44)`, `[+0x7C, +0x88)`, `[+0x87B8, +0x87C8)`.

- [ ] **Step 7: Write survey §9 and amend the spec**

§9.1 (Task 6 copies the leading bytes into `symbols/game_patches.csv`):

| Address | Name | Leading bytes | Deterministic replacement |
|---|---|---|---|
| `0x0013B0A0` | `cri_lock` | `A1A0EF250085C0752A566AFE` | the original without `ResumeThread([0x27D0E0])` |
| `0x0013B0E0` | `cri_unlock` | `FF0DA0EF25007519A1E0D02700` | the original without `SuspendThread([0x27D0E0])` |
| `0x0013B110` | `cri_server_handshake` | `56C705A4EF25000100000033F6` | the original loop with a 100 µs kernel delay between rounds (ruling R5) |
| `0x0015FA10` | `vblank_counter_read` | `A174512600C3` | `[0x00265174]` at once when the virtual clock has moved since its last return; `BlockUntilVerticalBlank` first when it is called again with the clock unchanged (the caller is spinning; amendment A1, pre-flight P2) |

Add the register record of Step 3 under the table (pre-flight P2). All four take no arguments and end in `RET` (C3), so each replacement is `XCDECL` with no parameters (`vblank_counter_read` returns its value in EAX). Each leading-byte string ends on an instruction boundary and covers the 5 bytes a `JMP rel32` overwrites.

Then §9.2 (callees with `RET n` and thunk names), §9.3 (the RDTSC verdict), §9.4 (the game object pointer from Step 3, the tick at `+0x87E0`, the exclusion byte ranges).

In the M4b spec, M4b-D6: add "and the vblank-counter read 0x15FA10, whose only caller 0x13A80 spins on it in pacing mode game+0x94 == 1: in deterministic mode it waits for the next field in the kernel before returning the counter (survey §9.1)". M4b-D8: replace the exclusion wording with A4's byte ranges, "hashed as zero bytes".

- [ ] **Step 8: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add docs/superpowers/notes/2026-10-05-m4b-survey.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "M4b survey section 9: the CRI glue sites, the vblank-counter spin, their callees, RDTSC sites and the hash exclusions, verified in Ghidra" -m "Read-only: read_memory, decompile_function, get_xrefs_to, get_assembly_context. Spec: M4b-D6 gains 0x15FA10 (the main loop's mode-1 spin on the vblank counter); M4b-D8's exclusions become byte ranges hashed as zero." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 3: The guest arena, always on

Spec M4b-D2, §4.1 (`libs/xplat`, `arena.{h,cpp}`), §1 criterion 4, risk M4b-R3; survey §1.1, §7.1, §8.1; rulings R1, R2; amendment A7.

**Files:**
- Modify: `libs/xplat/include/xplat/xplat.h`, `libs/xplat/src/win32/vm.cpp`
- Create: `libs/xkrnl/src/arena.h`, `libs/xkrnl/src/arena.cpp`
- Modify: `libs/xkrnl/CMakeLists.txt` (add `src/arena.cpp`), `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/low_pool.h`, `libs/xkrnl/src/low_pool.cpp`, `libs/xkrnl/src/mm.h`, `libs/xkrnl/src/mm.cpp`
- Create: `host/guest_arena.h`, `host/guest_arena.cpp`, `tests/probes/arena_probe.cpp`, `tests/xkrnl/test_arena.cpp`
- Modify: `host/CMakeLists.txt` (add `guest_arena.cpp`), `host/main.cpp`, `host/boot.h`, `host/boot.cpp`
- Modify (tests): `tests/xkrnl/test_memory.cpp`, `tests/xplat/test_xplat.cpp`, `tests/CMakeLists.txt`
- Modify: `README.md` (the `arena:` log lines), `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (amendment A7 into M4b-D2)

**Interfaces:**
- Consumes: survey §8.1 (the peak fits in 480 MB; the explicit-base addresses). Before Step 1 (pre-flight P15): if any explicit-base address in §8.1 lies outside 0x10000000-0x30000000, stop and report it to the controller: with the arena such a reservation fails with `STATUS_CONFLICTING_ADDRESSES` (amendment A7), and the plan does not cover that.
- Produces:
  - `libs/xplat/include/xplat/xplat.h`: `void* xplat_vm_reserve_fixed(void* address, size_t size);` — the reservation exactly at `address` (a multiple of `xplat_vm_granularity()`), or NULL.
  - `libs/xkrnl/include/xkrnl/kernel.h`:
    ```cpp
    struct GuestArenaRange { void* base = nullptr; size_t size = 0; };   // reserved, not committed; null: the kernel reserves its own
    struct MemoryRun { uint32_t base = 0; uint32_t size = 0; };            // guest address and bytes
    // in Config:  GuestArenaRange arena;
    // in Kernel:  std::vector<MemoryRun> committed_virtual_memory() const;   // committed pages of every NtAllocateVirtualMemory reservation, address order
    ```
  - `libs/xkrnl/src/arena.h` (`xkrnl::detail`): `enum class ArenaKind { Virtual, Mm, Pool }`, `struct ArenaRun { uintptr_t base; size_t size; }`, `struct ArenaStats`, `struct ArenaBlockInfo`, `class GuestArena` (methods below), `class ArenaReservation`, `constexpr size_t kOwnArenaBytes = 96 MB` (pre-flight P9). `KernelState::arena` is a `GuestArena`; `KernelState::pages` is gone.
  - `host/guest_arena.h`: `constexpr uintptr_t kGuestArenaBase = 0x10000000; constexpr size_t kGuestArenaBytes = 512 MB; struct GuestArenaReservation { void* base; size_t size; bool fixed; }; GuestArenaReservation reserve_guest_arena();`
  - `host/boot.h`: `int boot(const Options& opts, const GuestArenaReservation& arena, const void* reservation_start, const void* reservation_end);`
  - Log lines: `arena: 512 MB at 0x10000000`; or `arena: fixed base unavailable, lockstep disabled` (Warn) and `arena: 512 MB at 0x<base>`; `arena: high water <n> MB reserved, <m> MB committed, largest request <k> KB` each time the reserved peak passes another 16 MB.
  - ctest `arena_fixed_base`.

- [ ] **Step 1: Write the failing tests**

Append to `tests/xplat/test_xplat.cpp`:

```cpp
TEST_CASE("xplat_vm_reserve_fixed reserves exactly at the address or not at all (spec M4b-D2)") {
    const size_t granularity = xplat_vm_granularity();
    // Find a free spot: reserve anywhere, then give it back.
    void* spot = xplat_vm_reserve(nullptr, 4 * granularity, 1);
    REQUIRE(spot != nullptr);
    REQUIRE(xplat_vm_release(spot));
    void* fixed = xplat_vm_reserve_fixed(spot, 4 * granularity);
    CHECK(fixed == spot);
    CHECK(xplat_vm_reserve_fixed(spot, granularity) == nullptr);   // taken now
    // Not on the granularity: refused, not rounded down the way xplat_vm_reserve rounds.
    CHECK(xplat_vm_reserve_fixed(static_cast<uint8_t*>(spot) + 0x1000, granularity) == nullptr);
    CHECK(xplat_vm_reserve_fixed(nullptr, granularity) == nullptr);
    REQUIRE(xplat_vm_release(fixed));
}
```

Create `tests/xkrnl/test_arena.cpp`:

```cpp
// The guest arena (spec M4b-D2; plan rulings R1, R2): address-ordered first fit over one reserved range, per-page
// bookkeeping, and NtQueryVirtualMemory's view answered from that bookkeeping alone.
#include <doctest/doctest.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <vector>

#include "arena.h"

using namespace xkrnl::detail;

namespace {

constexpr int kReadWrite = XPLAT_VM_READ | XPLAT_VM_WRITE;

// 16 MB of reserved address space for one arena, released at the end of the test.
struct TestRange {
    static constexpr size_t kBytes = size_t(16) << 20;
    void* base = xplat_vm_reserve(nullptr, kBytes, 1);
    TestRange() { REQUIRE(base != nullptr); }
    ~TestRange() { xplat_vm_release(base); }
    TestRange(const TestRange&) = delete;
    TestRange& operator=(const TestRange&) = delete;
    uintptr_t at(size_t offset) const { return uintptr_t(base) + offset; }
};

void* ptr(uintptr_t address) {
    return reinterpret_cast<void*>(address);
}

}  // namespace

TEST_CASE("the arena hands out the lowest free range that fits, with the requested alignment (spec M4b-D2)") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v1 = a.reserve(0x3000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v1);
    CHECK(*v1 == r.at(0));
    const auto m1 = a.reserve(0x1000, 0x1000, ArenaKind::Mm, kReadWrite);   // page alignment: right behind v1
    REQUIRE(m1);
    CHECK(*m1 == r.at(0x3000));
    // 64 KB alignment skips the rest of the first granule; 0x1800 bytes are rounded up to two pages.
    const auto v2 = a.reserve(0x1800, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v2);
    CHECK(*v2 == r.at(0x10000));
    size_t released = 0;
    REQUIRE(a.release(*v1, ArenaKind::Virtual, &released));
    CHECK(released == 0x3000);
    const auto m2 = a.reserve(0x2000, 0x1000, ArenaKind::Mm, kReadWrite);   // the freed range is the lowest fit again
    REQUIRE(m2);
    CHECK(*m2 == r.at(0));
    CHECK_FALSE(a.release(*m2, ArenaKind::Virtual));        // the kind must match
    CHECK_FALSE(a.release(*m2 + 0x1000, ArenaKind::Mm));    // not the start of a block
    CHECK_FALSE(a.reserve(TestRange::kBytes, 0x1000, ArenaKind::Mm, kReadWrite));   // more than is free
}

TEST_CASE("reserve_at takes an exact free range and refuses one that is taken or leaves the arena") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    CHECK(a.reserve_at(r.at(0x20000), 0x10000, ArenaKind::Virtual, kReadWrite));
    CHECK_FALSE(a.reserve_at(r.at(0x28000), 0x1000, ArenaKind::Mm, kReadWrite));    // overlaps it
    CHECK_FALSE(a.reserve_at(r.at(TestRange::kBytes - 0x1000), 0x2000, ArenaKind::Virtual, kReadWrite));   // past the end
    CHECK_FALSE(a.reserve_at(r.at(0) - 0x10000, 0x1000, ArenaKind::Virtual, kReadWrite));   // before the start
    // First fit now finds the free run below the block too small and takes the one above it.
    const auto v = a.reserve(0x30000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    CHECK(*v == r.at(0x30000));
    CHECK(a.contains(ptr(r.at(0))));
    CHECK(a.contains(ptr(r.at(TestRange::kBytes - 1))));
    CHECK_FALSE(a.contains(ptr(r.at(TestRange::kBytes))));
}

TEST_CASE("pages are committed and decommitted inside one block, and the query reports runs of equal pages") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v + 0x1000, 0x2000, kReadWrite, ArenaKind::Virtual));
    auto* bytes = static_cast<uint8_t*>(ptr(*v + 0x1000));
    bytes[0] = 7;        // committed and writable
    bytes[0x1FFF] = 9;

    xplat_vm_region q = a.query(ptr(*v + 0x10));
    CHECK(q.state == XPLAT_VM_RESERVED);
    CHECK(q.base == ptr(*v));
    CHECK(q.allocation_base == ptr(*v));
    CHECK(q.size == 0x1000);
    CHECK(q.allocation_prot == kReadWrite);
    q = a.query(ptr(*v + 0x1800));
    CHECK(q.state == XPLAT_VM_COMMITTED);
    CHECK(q.base == ptr(*v + 0x1000));
    CHECK(q.allocation_base == ptr(*v));
    CHECK(q.size == 0x2000);
    CHECK(q.prot == kReadWrite);
    q = a.query(ptr(*v + 0x3000));
    CHECK(q.state == XPLAT_VM_RESERVED);
    CHECK(q.size == 0xD000);   // to the end of the block, not beyond
    q = a.query(ptr(*v + 0x10000));   // free space behind the block, up to the end of the arena
    CHECK(q.state == XPLAT_VM_FREE);
    CHECK(q.allocation_base == nullptr);
    CHECK(q.base == ptr(*v + 0x10000));
    CHECK(q.size == TestRange::kBytes - 0x10000);

    REQUIRE(a.decommit(*v + 0x1000, 0x1000, ArenaKind::Virtual));
    CHECK(a.query(ptr(*v + 0x1000)).state == XPLAT_VM_RESERVED);
    REQUIRE(a.commit(*v + 0x1000, 0x1000, kReadWrite, ArenaKind::Virtual));
    CHECK(bytes[0] == 0);        // a decommitted page reads as zero when committed again
    CHECK(bytes[0x1FFF] == 9);   // the second page stayed committed
    CHECK_FALSE(a.commit(*v + 0xF000, 0x2000, kReadWrite, ArenaKind::Virtual));   // runs out of the block
    CHECK_FALSE(a.commit(*v, 0x1000, kReadWrite, ArenaKind::Mm));                 // the wrong kind
    CHECK_FALSE(a.commit(*v + 0x10000, 0x1000, kReadWrite, ArenaKind::Virtual));  // free space
}

TEST_CASE("protect changes committed pages only and reports the old protection") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x4000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v, 0x3000, kReadWrite, ArenaKind::Virtual));
    int old = -1;
    REQUIRE(a.protect(*v, 0x1000, XPLAT_VM_READ, &old));
    CHECK(old == kReadWrite);
    CHECK(a.page_protection(ptr(*v)) == XPLAT_VM_READ);
    CHECK(a.query(ptr(*v)).size == 0x1000);              // the run splits at the changed page
    CHECK(a.query(ptr(*v + 0x1000)).prot == kReadWrite);
    CHECK_FALSE(a.protect(*v + 0x2000, 0x2000, kReadWrite, nullptr));   // the fourth page is only reserved
    CHECK(a.page_protection(ptr(*v + 0x3000)) == -1);
}

TEST_CASE("a committed NOACCESS page splits a committed run (pre-flight P11)") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v = a.reserve(0x3000, 0x10000, ArenaKind::Virtual, kReadWrite);
    REQUIRE(v);
    REQUIRE(a.commit(*v, 0x3000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.protect(*v + 0x1000, 0x1000, XPLAT_VM_NOACCESS, nullptr));
    const std::vector<ArenaRun> runs = a.committed_runs(ArenaKind::Virtual);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].base == *v);
    CHECK(runs[0].size == 0x1000);
    CHECK(runs[1].base == *v + 0x2000);
    CHECK(runs[1].size == 0x1000);
    CHECK(a.stats().committed == 0x3000);   // still committed, only not hashed
}

TEST_CASE("committed runs and the statistics follow the bookkeeping") {
    TestRange r;
    GuestArena a(r.at(0), TestRange::kBytes);
    const auto v1 = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);   // at 0
    const auto m = a.reserve(0x1000, 0x1000, ArenaKind::Mm, kReadWrite);          // at 0x10000
    const auto v2 = a.reserve(0x10000, 0x10000, ArenaKind::Virtual, kReadWrite);  // at 0x20000
    REQUIRE(v1);
    REQUIRE(m);
    REQUIRE(v2);
    CHECK(a.take_peak_step(0x10000));         // the peak passed one step...
    CHECK_FALSE(a.take_peak_step(0x100000));  // ...but not a 1 MB one
    REQUIRE(a.commit(*v1, 0x2000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.commit(*v1 + 0x3000, 0x1000, kReadWrite, ArenaKind::Virtual));
    REQUIRE(a.commit(*m, 0x1000, kReadWrite, ArenaKind::Mm));
    REQUIRE(a.commit(*v2 + 0x8000, 0x1000, XPLAT_VM_READ, ArenaKind::Virtual));
    const std::vector<ArenaRun> virtual_runs = a.committed_runs(ArenaKind::Virtual);
    REQUIRE(virtual_runs.size() == 3);
    CHECK(virtual_runs[0].base == *v1);
    CHECK(virtual_runs[0].size == 0x2000);
    CHECK(virtual_runs[1].base == *v1 + 0x3000);
    CHECK(virtual_runs[1].size == 0x1000);
    CHECK(virtual_runs[2].base == *v2 + 0x8000);
    CHECK(virtual_runs[2].size == 0x1000);
    REQUIRE(a.committed_runs(ArenaKind::Mm).size() == 1);
    ArenaStats s = a.stats();
    CHECK(s.reserved == 0x21000);
    CHECK(s.committed == 0x5000);
    CHECK(s.largest_request == 0x10000);
    REQUIRE(a.release(*v1, ArenaKind::Virtual));
    s = a.stats();
    CHECK(s.reserved == 0x11000);
    CHECK(s.committed == 0x2000);
    CHECK(s.peak_reserved == 0x21000);
    CHECK(s.peak_committed == 0x5000);
}
```

Append to `tests/xkrnl/test_memory.cpp` (and add `#include "kernel_state.h"` to its includes: two cases look at `detail::state().arena`):

```cpp
TEST_CASE("NtQueryVirtualMemory answers from the arena: each reservation is its own allocation (spec M4b-D2)") {
    KernelFixture f;
    PVOID a = nullptr, b = nullptr;
    SIZE_T size_a = 0x10000, size_b = 0x10000;
    REQUIRE(NtAllocateVirtualMemory(&a, 0, &size_a, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(NtAllocateVirtualMemory(&b, 0, &size_b, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE) == STATUS_SUCCESS);
    REQUIRE(uintptr_t(b) == uintptr_t(a) + 0x10000);   // first fit: back to back
    MEMORY_BASIC_INFORMATION info{};
    REQUIRE(NtQueryVirtualMemory(static_cast<uint8_t*>(b) + 0x10, &info) == STATUS_SUCCESS);
    // The arena is one OS reservation, so VirtualQuery would name the arena's base here.
    CHECK(info.AllocationBase == b);
    CHECK(info.AllocationProtect == PAGE_READWRITE);   // the reservation's own protection, not the OS's NOACCESS
    CHECK(info.RegionSize == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, &info) == STATUS_SUCCESS);
    CHECK(info.RegionSize == 0x10000);                 // stops at a's end, although b's pages look the same
    PVOID release = b;
    SIZE_T zero = 0;
    REQUIRE(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);
    CHECK(zero == 0x10000);
    REQUIRE(NtQueryVirtualMemory(a, &info) == STATUS_SUCCESS);
    CHECK(info.State == MEM_COMMIT);                   // a is untouched
    release = a;
    zero = 0;
    CHECK(NtFreeVirtualMemory(&release, &zero, MEM_RELEASE) == STATUS_SUCCESS);
}

TEST_CASE("Mm memory is page-aligned, honours a larger alignment, and shares the arena with the pool (amendment A7)") {
    KernelFixture f;
    void* p = MmAllocateContiguousMemory(0x1000);
    void* q = MmAllocateContiguousMemory(0x1000);
    REQUIRE(p != nullptr);
    REQUIRE(q != nullptr);
    CHECK(uintptr_t(q) == uintptr_t(p) + 0x1000);   // page alignment: no 64 KB granule per allocation any more
    void* aligned = MmAllocateContiguousMemoryEx(0x1000, 0, 0xFFFFFFFF, 0x10000, PAGE_READWRITE);
    REQUIRE(aligned != nullptr);
    CHECK(uintptr_t(aligned) % 0x10000 == 0);
    void* block = ExAllocatePool(16);
    REQUIRE(block != nullptr);
    const detail::GuestArena& arena = detail::state().arena;
    CHECK(arena.contains(p));
    CHECK(arena.contains(block));
    CHECK(uintptr_t(block) < uintptr_t(p));                // the pool is the arena's first 32 MB (ruling R1)
    CHECK(uintptr_t(block) - arena.base() < (size_t(32) << 20));
    MmFreeContiguousMemory(aligned);
    MmFreeContiguousMemory(q);
    MmFreeContiguousMemory(p);
    ExFreePool(block);
}

TEST_CASE("an explicit-base reservation must name free arena space (amendment A7)") {
    KernelFixture f;
    const detail::GuestArena& arena = detail::state().arena;
    // Just below the arena, or just past it when the arena starts too low (pre-flight P8: test arenas can sit anywhere
    // below 2 GB, including at the top, where "past the end" would leave the guest range).
    const uintptr_t outside = arena.base() >= 0x20000 ? arena.base() - 0x10000 : arena.base() + arena.size();
    PVOID base = reinterpret_cast<PVOID>(outside);
    SIZE_T size = 0x10000;
    CHECK(NtAllocateVirtualMemory(&base, 0, &size, MEM_RESERVE, PAGE_READWRITE) == STATUS_CONFLICTING_ADDRESSES);
}
```

Create `tests/probes/arena_probe.cpp`:

```cpp
// Spec M4b-R3: in a fresh process, before anything else maps memory, the fixed guest arena range is free. jsrf.exe makes
// the same call first thing in main(); this probe links the same host libraries, so it sees the same start-up mappings.
#include <cstdint>
#include <cstdio>

#include "guest_arena.h"

int main() {
    const host::GuestArenaReservation arena = host::reserve_guest_arena();
    std::printf("arena: %s at 0x%08X\n", arena.fixed ? "fixed" : "fallback", unsigned(uintptr_t(arena.base)));
    return arena.fixed ? 0 : 1;
}
```

In `tests/CMakeLists.txt`: add `xkrnl/test_arena.cpp` to the kernel tests' `target_sources` list; inside the first `if(JSRF_BUILD_HOST)` block that adds probes, add:

```cmake
  # Spec M4b-R3: the fixed guest arena range (0x10000000, 512 MB) is free in a fresh process.
  add_executable(jsrf_arena_probe probes/arena_probe.cpp)
  target_link_libraries(jsrf_arena_probe PRIVATE jsrf_host_core)
  target_compile_features(jsrf_arena_probe PRIVATE cxx_std_20)
  target_link_options(jsrf_arena_probe PRIVATE /LARGEADDRESSAWARE)
  add_test(NAME arena_fixed_base COMMAND jsrf_arena_probe)
```

- [ ] **Step 2: Run the build to see it fail**

`build.ps1 -Preset win-x86-debug -NoTest`. Expected: compile errors (`xplat_vm_reserve_fixed`, `arena.h`, `GuestArena`, `detail::state().arena`, `guest_arena.h` do not exist).

- [ ] **Step 3: `xplat_vm_reserve_fixed`**

In `xplat.h`, after `xplat_vm_reserve`:

```c
/* Reserves `size` bytes exactly at `address`, which must be a multiple of xplat_vm_granularity(); NULL if any of that
 * range is taken or the address is not aligned (it is never moved or rounded). The guest arena (spec M4b-D2). */
void* xplat_vm_reserve_fixed(void* address, size_t size);
```

In `libs/xplat/src/win32/vm.cpp`, after `xplat_vm_reserve`:

```cpp
extern "C" void* xplat_vm_reserve_fixed(void* address, size_t size) {
    // VirtualAlloc would round an unaligned address down to the granularity; a fixed reservation must start exactly
    // where it was asked to, so an unaligned one is refused instead.
    if (!address || uintptr_t(address) % system_info().dwAllocationGranularity != 0) return nullptr;
    void* r = VirtualAlloc(address, size, MEM_RESERVE, PAGE_NOACCESS);
    if (r && r != address) {
        VirtualFree(r, 0, MEM_RELEASE);
        return nullptr;
    }
    return r;
}
```

- [ ] **Step 4: The arena**

Create `libs/xkrnl/src/arena.h`:

```cpp
#pragma once
// The guest arena (spec M4b-D2): one range of address space that every address xkrnl hands the guest comes from:
// NtAllocateVirtualMemory reservations, Mm* memory, and the low pool at offset 0 (plan ruling R1). Address-ordered
// first fit, so the same requests in the same order get the same addresses whatever else the process has mapped (the
// old next-fit search among the driver's allocations moved the heap by multiples of 64 KB between runs, survey §1.1).
//
// The whole range is one OS reservation, so the OS cannot say where a guest reservation starts or ends (VirtualQuery's
// AllocationBase is the arena's base). The arena therefore keeps its own bookkeeping for every block, page by page
// (plan ruling R2), and NtQueryVirtualMemory, NtFreeVirtualMemory and MmQueryAllocationSize answer from it. It also
// makes the OS calls that change pages (commit, decommit, protect), so the two cannot drift apart. Thread-safe.
#include <xplat/xplat.h>

#include <cstddef>
#include <cstdint>
#include <map>
#include <mutex>
#include <optional>
#include <vector>

#include "xkrnl/kernel.h"

namespace xkrnl::detail {

// Who owns a block. Only Virtual blocks can be freed or decommitted through NtFreeVirtualMemory, and only they are
// hashed (spec M4b-D8 "heap"); Mm blocks are MmAllocate*/MmFree* memory; the one Pool block is the low pool.
enum class ArenaKind : uint8_t { Virtual, Mm, Pool };

struct ArenaRun {
    uintptr_t base = 0;
    size_t size = 0;
};

// Bytes in Virtual and Mm blocks (the pool is not counted): now, the highest so far, and the largest single block.
struct ArenaStats {
    size_t reserved = 0, committed = 0;
    size_t peak_reserved = 0, peak_committed = 0;
    size_t largest_request = 0;
};

struct ArenaBlockInfo {
    uintptr_t base = 0;
    size_t size = 0;
    ArenaKind kind = ArenaKind::Virtual;
};

class GuestArena {
public:
    // [base, base + size) must already be reserved and not committed; base must be on the allocation granularity.
    GuestArena(uintptr_t base, size_t size);
    ~GuestArena();   // decommits what is still committed; whoever reserved the range releases it
    GuestArena(const GuestArena&) = delete;
    GuestArena& operator=(const GuestArena&) = delete;

    uintptr_t base() const { return base_; }
    size_t size() const { return size_; }
    bool contains(const void* p) const;

    // The lowest free range of `size` bytes (rounded up to whole pages) that starts on a multiple of `alignment`,
    // now a block of `kind` with every page reserved. nullopt if nothing fits.
    std::optional<uintptr_t> reserve(size_t size, size_t alignment, ArenaKind kind, int allocation_prot);
    // The exact range [start, start + size rounded up to pages); `start` must be page-aligned and the range free.
    bool reserve_at(uintptr_t start, size_t size, ArenaKind kind, int allocation_prot);
    // Gives back the whole block that starts at `base` (its pages are decommitted first). False if no block of
    // `kind` starts there. `size_out` receives the block's size.
    bool release(uintptr_t base, ArenaKind kind, size_t* size_out = nullptr);

    // [start, start + size), rounded out to whole pages, must lie inside one block of `kind`.
    bool commit(uintptr_t start, size_t size, int prot, ArenaKind kind);
    bool decommit(uintptr_t start, size_t size, ArenaKind kind);
    // Every page of the range must be committed (Virtual or Mm blocks). `old_prot` gets the first page's protection.
    bool protect(uintptr_t start, size_t size, int prot, int* old_prot);

    std::optional<ArenaBlockInfo> block_containing(const void* p) const;
    // NtQueryVirtualMemory's view of the page that holds `p`, which must be inside the arena: in a block, the run of
    // pages from there with the same state and protection (never past the block's end); in free space, the free run
    // up to the next block or the end of the arena.
    xplat_vm_region query(const void* p) const;
    int page_protection(const void* p) const;   // XPLAT_VM_* of a committed page, -1 otherwise

    // The committed, readable pages of every block of `kind`, in address order; neighbouring readable pages of one block
    // form one run whatever else their protection says. A committed NOACCESS page splits a run (pre-flight P11): the
    // frame hash reads every run, and reading that page would fault.
    std::vector<ArenaRun> committed_runs(ArenaKind kind) const;
    ArenaStats stats() const;
    // True once each time the reserved peak passes another multiple of `step` (the arena: high-water log line).
    bool take_peak_step(size_t step);

private:
    static constexpr int8_t kReservedPage = -1;
    struct Block {
        size_t size = 0;
        ArenaKind kind = ArenaKind::Virtual;
        int allocation_prot = 0;
        std::vector<int8_t> pages;   // per page: kReservedPage, or the XPLAT_VM_* protection of a committed page
    };
    void take_locked(uintptr_t start, size_t length, ArenaKind kind, int allocation_prot);
    void give_back_locked(uintptr_t start, size_t length);
    // The block holding [start, start + length) entirely, or nullptr.
    Block* block_for_locked(uintptr_t start, size_t length, uintptr_t& block_base);
    const Block* block_at_or_before_locked(uintptr_t p, uintptr_t& block_base) const;

    const uintptr_t base_;
    const size_t size_;
    const size_t page_;
    mutable std::mutex lock_;
    std::map<uintptr_t, size_t> free_;    // start -> length; neighbours are merged
    std::map<uintptr_t, Block> blocks_;   // start -> block
    ArenaStats stats_;
    size_t reported_steps_ = 0;
};

// The arena's address range: the one the host reserved (jsrf.exe, first thing in main()), or, when the host gave
// none, one this kernel reserves anywhere below 2 GB and releases again (unit tests, amendment A7). 96 MB: the 32 MB pool
// plus 64 MB (pre-flight P9: jsrf_tests.exe is not large-address-aware and loads D3D12, so 256 MB contiguous could
// fail, and a failure aborts the whole unit run).
constexpr size_t kOwnArenaBytes = size_t(96) << 20;
class ArenaReservation {
public:
    explicit ArenaReservation(const GuestArenaRange& given);
    ~ArenaReservation();
    ArenaReservation(const ArenaReservation&) = delete;
    ArenaReservation& operator=(const ArenaReservation&) = delete;
    uintptr_t base() const { return base_; }
    size_t size() const { return size_; }

private:
    void* owned_ = nullptr;
    uintptr_t base_ = 0;
    size_t size_ = 0;
};

}  // namespace xkrnl::detail
```

Create `libs/xkrnl/src/arena.cpp`:

```cpp
#include "arena.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

#include "align.h"

namespace xkrnl::detail {

GuestArena::GuestArena(uintptr_t base, size_t size) : base_(base), size_(size), page_(xplat_vm_page_size()) {
    free_[base] = size;
}

GuestArena::~GuestArena() {
    for (const auto& [start, block] : blocks_) xplat_vm_decommit(reinterpret_cast<void*>(start), block.size);
}

bool GuestArena::contains(const void* p) const {
    const uintptr_t a = uintptr_t(p);
    return a >= base_ && a - base_ < size_;
}

std::optional<uintptr_t> GuestArena::reserve(size_t size, size_t alignment, ArenaKind kind, int allocation_prot) {
    if (size == 0 || size > size_ || alignment == 0) return std::nullopt;   // checked before rounding can wrap
    const size_t length = round_up(size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto& [start, free_length] : free_) {
        const uintptr_t aligned = round_up(start, alignment);
        const size_t skipped = aligned - start;
        if (skipped > free_length || free_length - skipped < length) continue;
        take_locked(aligned, length, kind, allocation_prot);
        return aligned;
    }
    return std::nullopt;
}

bool GuestArena::reserve_at(uintptr_t start, size_t size, ArenaKind kind, int allocation_prot) {
    if (size == 0 || start % page_ != 0 || !contains(reinterpret_cast<void*>(start))) return false;
    if (size > base_ + size_ - start) return false;
    const size_t length = round_up(size, page_);
    if (length > base_ + size_ - start) return false;
    std::lock_guard<std::mutex> guard(lock_);
    auto run = free_.upper_bound(start);   // the first free run that starts after `start`
    if (run == free_.begin()) return false;
    --run;                                 // the last one that starts at or before it
    if (start + length > run->first + run->second) return false;   // not entirely inside that free run
    take_locked(start, length, kind, allocation_prot);
    return true;
}

void GuestArena::take_locked(uintptr_t start, size_t length, ArenaKind kind, int allocation_prot) {
    auto run = std::prev(free_.upper_bound(start));   // the free run that holds [start, start + length)
    const uintptr_t run_start = run->first;
    const uintptr_t run_end = run->first + run->second;
    free_.erase(run);
    if (start > run_start) free_[run_start] = start - run_start;
    if (run_end > start + length) free_[start + length] = run_end - (start + length);
    Block block;
    block.size = length;
    block.kind = kind;
    block.allocation_prot = allocation_prot;
    block.pages.assign(length / page_, kReservedPage);
    blocks_[start] = std::move(block);
    if (kind != ArenaKind::Pool) {
        stats_.reserved += length;
        stats_.peak_reserved = std::max(stats_.peak_reserved, stats_.reserved);
        stats_.largest_request = std::max(stats_.largest_request, length);
    }
}

void GuestArena::give_back_locked(uintptr_t start, size_t length) {
    // Merge with the free run right after and the one right before, as LowPool does.
    const auto next = free_.find(start + length);
    if (next != free_.end()) {
        length += next->second;
        free_.erase(next);
    }
    auto prev = free_.lower_bound(start);
    if (prev != free_.begin()) {
        --prev;
        if (prev->first + prev->second == start) {
            start = prev->first;
            length += prev->second;
            free_.erase(prev);
        }
    }
    free_[start] = length;
}

bool GuestArena::release(uintptr_t base, ArenaKind kind, size_t* size_out) {
    std::lock_guard<std::mutex> guard(lock_);
    const auto it = blocks_.find(base);
    if (it == blocks_.end() || it->second.kind != kind) return false;
    const Block& block = it->second;
    // Decommitted first, so the range reads as zero the next time any block commits it.
    xplat_vm_decommit(reinterpret_cast<void*>(base), block.size);
    if (kind != ArenaKind::Pool) {
        const size_t committed = size_t(std::count_if(block.pages.begin(), block.pages.end(),
                                                      [](int8_t p) { return p != kReservedPage; })) * page_;
        stats_.reserved -= block.size;
        stats_.committed -= committed;
    }
    const size_t length = block.size;
    if (size_out) *size_out = length;
    blocks_.erase(it);
    give_back_locked(base, length);
    return true;
}

GuestArena::Block* GuestArena::block_for_locked(uintptr_t start, size_t length, uintptr_t& block_base) {
    auto it = blocks_.upper_bound(start);
    if (it == blocks_.begin()) return nullptr;
    --it;
    if (start < it->first || start + length > it->first + it->second.size) return nullptr;
    block_base = it->first;
    return &it->second;
}

const GuestArena::Block* GuestArena::block_at_or_before_locked(uintptr_t p, uintptr_t& block_base) const {
    auto it = blocks_.upper_bound(p);
    if (it == blocks_.begin()) return nullptr;
    --it;
    if (p >= it->first + it->second.size) return nullptr;
    block_base = it->first;
    return &it->second;
}

bool GuestArena::commit(uintptr_t start, size_t size, int prot, ArenaKind kind) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind != kind) return false;
    if (!xplat_vm_commit(reinterpret_cast<void*>(first), end - first, prot)) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        int8_t& state = block->pages[(page - block_base) / page_];
        if (state == kReservedPage && kind != ArenaKind::Pool) stats_.committed += page_;
        state = int8_t(prot);
    }
    stats_.peak_committed = std::max(stats_.peak_committed, stats_.committed);
    return true;
}

bool GuestArena::decommit(uintptr_t start, size_t size, ArenaKind kind) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind != kind) return false;
    if (!xplat_vm_decommit(reinterpret_cast<void*>(first), end - first)) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        int8_t& state = block->pages[(page - block_base) / page_];
        if (state != kReservedPage && kind != ArenaKind::Pool) stats_.committed -= page_;
        state = kReservedPage;
    }
    return true;
}

bool GuestArena::protect(uintptr_t start, size_t size, int prot, int* old_prot) {
    const uintptr_t first = round_down(start, page_);
    const uintptr_t end = round_up(start + size, page_);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    Block* block = block_for_locked(first, end - first, block_base);
    if (!block || block->kind == ArenaKind::Pool) return false;
    for (uintptr_t page = first; page < end; page += page_) {
        if (block->pages[(page - block_base) / page_] == kReservedPage) return false;   // NT: STATUS_NOT_COMMITTED
    }
    if (!xplat_vm_protect(reinterpret_cast<void*>(first), end - first, prot, nullptr)) return false;
    if (old_prot) *old_prot = block->pages[(first - block_base) / page_];
    for (uintptr_t page = first; page < end; page += page_) block->pages[(page - block_base) / page_] = int8_t(prot);
    return true;
}

std::optional<ArenaBlockInfo> GuestArena::block_containing(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    const Block* block = block_at_or_before_locked(uintptr_t(p), block_base);
    if (!block) return std::nullopt;
    return ArenaBlockInfo{block_base, block->size, block->kind};
}

xplat_vm_region GuestArena::query(const void* p) const {
    const uintptr_t page = round_down(uintptr_t(p), page_);
    xplat_vm_region r{};
    r.base = reinterpret_cast<void*>(page);
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    if (const Block* block = block_at_or_before_locked(page, block_base)) {
        const size_t first = (page - block_base) / page_;
        const int8_t state = block->pages[first];
        size_t last = first;
        while (last + 1 < block->pages.size() && block->pages[last + 1] == state) ++last;
        r.allocation_base = reinterpret_cast<void*>(block_base);
        r.size = (last - first + 1) * page_;
        r.state = state == kReservedPage ? XPLAT_VM_RESERVED : XPLAT_VM_COMMITTED;
        r.prot = state == kReservedPage ? XPLAT_VM_NOACCESS : state;
        r.allocation_prot = block->allocation_prot;
        return r;
    }
    // Free space: up to the next block, or the end of the arena.
    const auto next = blocks_.upper_bound(page);
    const uintptr_t end = next == blocks_.end() ? base_ + size_ : next->first;
    r.allocation_base = nullptr;
    r.size = end - page;
    r.state = XPLAT_VM_FREE;
    r.prot = XPLAT_VM_NOACCESS;
    r.allocation_prot = XPLAT_VM_NOACCESS;
    return r;
}

int GuestArena::page_protection(const void* p) const {
    std::lock_guard<std::mutex> guard(lock_);
    uintptr_t block_base = 0;
    const Block* block = block_at_or_before_locked(uintptr_t(p), block_base);
    if (!block) return -1;
    const int8_t state = block->pages[(uintptr_t(p) - block_base) / page_];
    return state == kReservedPage ? -1 : state;
}

std::vector<ArenaRun> GuestArena::committed_runs(ArenaKind kind) const {
    std::vector<ArenaRun> runs;
    std::lock_guard<std::mutex> guard(lock_);
    for (const auto& [start, block] : blocks_) {
        if (block.kind != kind) continue;
        const auto readable = [&block](size_t i) {
            return block.pages[i] != kReservedPage && (block.pages[i] & XPLAT_VM_READ) != 0;
        };
        for (size_t i = 0; i < block.pages.size();) {
            if (!readable(i)) {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < block.pages.size() && readable(j)) ++j;
            runs.push_back({start + i * page_, (j - i) * page_});
            i = j;
        }
    }
    return runs;
}

ArenaStats GuestArena::stats() const {
    std::lock_guard<std::mutex> guard(lock_);
    return stats_;
}

bool GuestArena::take_peak_step(size_t step) {
    std::lock_guard<std::mutex> guard(lock_);
    const size_t steps = stats_.peak_reserved / step;
    if (steps <= reported_steps_) return false;
    reported_steps_ = steps;
    return true;
}

ArenaReservation::ArenaReservation(const GuestArenaRange& given) {
    if (given.base) {
        base_ = uintptr_t(given.base);
        size_ = given.size;
        return;
    }
    owned_ = xplat_vm_reserve(nullptr, kOwnArenaBytes, 1);
    if (!owned_) {
        // Nothing the guest can be given would exist without it, like the pool before it.
        std::fprintf(stderr, "xkrnl: cannot reserve %zu bytes below 2 GB for the guest arena\n", kOwnArenaBytes);
        std::abort();
    }
    base_ = uintptr_t(owned_);
    size_ = kOwnArenaBytes;
}

ArenaReservation::~ArenaReservation() {
    if (owned_) xplat_vm_release(owned_);
}

}  // namespace xkrnl::detail
```

- [ ] **Step 5: The low pool over the arena, and the kernel's state**

`low_pool.h`: add a second constructor and a member:

```cpp
    // A pool over `capacity` bytes at `region` that someone else reserved and committed: the guest arena's first
    // 32 MB (spec M4b-D2, plan ruling R1). The pool neither commits nor releases them.
    LowPool(uint8_t* region, size_t capacity);
    ...
    bool owns_region_ = true;   // false for an external region
```

`low_pool.cpp`:

```cpp
LowPool::LowPool(uint8_t* region, size_t capacity) : base_(region), capacity_(capacity), owns_region_(false) {
    free_[0] = capacity_;
}

LowPool::~LowPool() {
    if (base_ && owns_region_) xplat_vm_release(base_);
}
```

(The existing `explicit LowPool(size_t capacity)` stays for `test_low_pool.cpp`; `owns_region_` keeps its default `true` there. Member order in the class: put `owns_region_` after `capacity_`.)

`kernel.h`: before `struct Config`, add `GuestArenaRange` and `MemoryRun` (Interfaces above); in `Config`, add:

```cpp
    // The guest arena's address range (spec M4b-D2), reserved but not committed: jsrf.exe reserves 512 MB at
    // 0x10000000 first thing in main(). Left null, the kernel reserves its own 96 MB anywhere below 2 GB (tests).
    GuestArenaRange arena;
```

and in `class Kernel`:

```cpp
    // The committed pages of every NtAllocateVirtualMemory reservation, in address order (spec M4b-D8 "heap").
    std::vector<MemoryRun> committed_virtual_memory() const;
```

`kernel_state.h`: include `"arena.h"`; replace the `LowPool pool;` line's neighbourhood so the members read, in this order:

```cpp
    // The guest arena (spec M4b-D2): its range, the allocator over it, and the low pool carved out of its first 32 MB
    // (plan ruling R1). Members are constructed in this order, and everything after the pool allocates from it.
    ArenaReservation arena_range;
    GuestArena arena;
    LowPool pool;
```

and delete `PageAllocations pages;`. In `kernel.cpp`, the constructor's initializer list becomes `... hooks(h), arena_range(config.arena), arena(arena_range.base(), arena_range.size()), pool(carve_low_pool(arena), kLowPoolCapacity), ob(pool), ...`, with, in the anonymous namespace below `kLowPoolCapacity`:

```cpp
// The low pool is the arena's first 32 MB, committed read/write/execute up front as before (plan ruling R1; spec M2
// §4.4: the Xbox CPU has no no-execute bit and ExAllocatePool memory comes from here).
uint8_t* carve_low_pool(GuestArena& arena) {
    const int rwx = XPLAT_VM_READ | XPLAT_VM_WRITE | XPLAT_VM_EXEC;
    if (!arena.reserve_at(arena.base(), kLowPoolCapacity, ArenaKind::Pool, rwx) ||
        !arena.commit(arena.base(), kLowPoolCapacity, rwx, ArenaKind::Pool)) {
        std::fprintf(stderr, "xkrnl: cannot place the %zu-byte kernel pool in the guest arena\n", kLowPoolCapacity);
        std::abort();
    }
    return reinterpret_cast<uint8_t*>(arena.base());
}
```

and at the end of `kernel.cpp`:

```cpp
std::vector<MemoryRun> Kernel::committed_virtual_memory() const {
    std::vector<MemoryRun> runs;
    for (const detail::ArenaRun& r : state_->arena.committed_runs(detail::ArenaKind::Virtual))
        runs.push_back({uint32_t(r.base), uint32_t(r.size)});   // the arena is below 2 GB
    return runs;
}
```

- [ ] **Step 6: `mm.cpp` on the arena**

Delete `class PageAllocations` from `mm.h` (the header keeps only what is still declared there; if nothing remains, delete `mm.h` and its includes) and its definitions, `reservation_size`, and `owned_by_kernel` from `mm.cpp`. Update the file's top comment: "Everything comes from the guest arena (spec M4b-D2, src/arena.h)". Then:

1. In the anonymous namespace, replace `decommit_pages` and add two helpers:

```cpp
// Each time the arena's reserved peak passes another 16 MB, one line says how full it is (the arena holds 512 MB in
// jsrf.exe; survey §8.1 has the measured peak).
constexpr size_t kArenaReportStep = size_t(16) << 20;
void report_arena_peak(KernelState& k) {
    if (!k.arena.take_peak_step(kArenaReportStep)) return;
    const ArenaStats s = k.arena.stats();
    log(LogLevel::Info, "arena: high water %zu MB reserved, %zu MB committed, largest request %zu KB",
        s.peak_reserved >> 20, s.peak_committed >> 20, s.largest_request >> 10);
}

// MEM_DECOMMIT, and MEM_RELEASE of part of a reservation (see NtFreeVirtualMemory): decommits the pages from `address`
// up to `address + size`, or, when size is 0, up to the end of the reservation (NT's meaning of 0). The range must lie
// inside one NtAllocateVirtualMemory reservation. Reports the page-rounded range through the two out parameters.
NTSTATUS decommit_pages(KernelState& k, uintptr_t address, size_t size, PVOID* base_out, SIZE_T* size_out) {
    const std::optional<ArenaBlockInfo> block = k.arena.block_containing(reinterpret_cast<void*>(address));
    if (!block || block->kind != ArenaKind::Virtual) return STATUS_MEMORY_NOT_ALLOCATED;
    const size_t page = xplat_vm_page_size();
    const uintptr_t block_end = block->base + block->size;
    const uintptr_t start = round_down(address, page);
    const uintptr_t end = size == 0 ? block_end : round_up(address + size, page);
    if (end > block_end) return STATUS_MEMORY_NOT_ALLOCATED;
    if (!k.arena.decommit(start, end - start, ArenaKind::Virtual)) return STATUS_MEMORY_NOT_ALLOCATED;
    *base_out = reinterpret_cast<PVOID>(start);
    *size_out = end - start;
    return STATUS_SUCCESS;
}

// MmAllocateContiguousMemory(Ex) and MmAllocateSystemMemory: whole pages, committed, from the arena.
void* allocate_mm(size_t bytes, size_t alignment, int prot) {
    // The upper limit is checked before rounding: rounding a size near 4 GB up to a whole page wraps to 0 in 32 bits.
    if (bytes == 0 || bytes > kGuestAddressLimit) return nullptr;
    KernelState& k = state();
    const size_t length = round_up(bytes, xplat_vm_page_size());
    const std::optional<uintptr_t> p = k.arena.reserve(length, alignment, ArenaKind::Mm, prot);
    if (!p) return nullptr;
    if (!k.arena.commit(*p, length, prot, ArenaKind::Mm)) {
        k.arena.release(*p, ArenaKind::Mm);
        return nullptr;
    }
    report_arena_peak(k);
    return reinterpret_cast<void*>(*p);
}
```

2. `NtAllocateVirtualMemory`: after the existing validation (unchanged), replace the reserve/commit body with:

```cpp
    detail::KernelState& k = detail::state();
    if ((type & MEM_RESERVE) != 0 || base == 0) {
        // NT rules: a reservation starts on an allocation-granularity boundary and covers whole pages.
        const uintptr_t start = base ? detail::round_down(base, xplat_vm_granularity()) : 0;
        const size_t length = base ? detail::round_up(base + size, page) - start : detail::round_up(size, page);
        uintptr_t reserved = start;
        if (base) {
            // Amendment A7: an explicit base must name free space in the arena.
            if (!k.arena.reserve_at(start, length, detail::ArenaKind::Virtual, prot)) return STATUS_CONFLICTING_ADDRESSES;
        } else {
            // 64 KB alignment: the Xbox's allocation granularity (spec M4b-D2).
            const std::optional<uintptr_t> found =
                k.arena.reserve(length, xplat_vm_granularity(), detail::ArenaKind::Virtual, prot);
            if (!found) return STATUS_NO_MEMORY;
            reserved = *found;
        }
        if ((type & MEM_COMMIT) && !k.arena.commit(reserved, length, prot, detail::ArenaKind::Virtual)) {
            k.arena.release(reserved, detail::ArenaKind::Virtual);
            return STATUS_NO_MEMORY;
        }
        detail::report_arena_peak(k);
        base = reserved;
        size = length;
    } else {
        // MEM_COMMIT alone: whole pages inside an existing reservation.
        const uintptr_t start = detail::round_down(base, page);
        const size_t length = detail::round_up(base + size, page) - start;
        if (!k.arena.commit(start, length, prot, detail::ArenaKind::Virtual)) return STATUS_CONFLICTING_ADDRESSES;
        base = start;
        size = length;
    }
```

(keep the "NT treats MEM_COMMIT without a base address..." comment above the `if`).

3. `NtFreeVirtualMemory`:

```cpp
NTSTATUS XBOXAPI NtFreeVirtualMemory(PVOID* BaseAddress, SIZE_T* RegionSize, ULONG FreeType) {
    if (FreeType != MEM_RELEASE && FreeType != MEM_DECOMMIT) return STATUS_INVALID_PARAMETER;
    const uintptr_t address = uintptr_t(*BaseAddress);
    if (!detail::in_guest_range(address, *RegionSize)) return STATUS_INVALID_PARAMETER;
    detail::KernelState& k = detail::state();
    // Only NtAllocateVirtualMemory reservations are freed here. The pool and Mm* memory belong to other parts of the
    // kernel, which would free them a second time later; on the Xbox they are above 0x80000000, so
    // NtFreeVirtualMemory refuses them there too.
    const std::optional<detail::ArenaBlockInfo> block = k.arena.block_containing(*BaseAddress);
    if (!block || block->kind != detail::ArenaKind::Virtual) return STATUS_MEMORY_NOT_ALLOCATED;
    if (FreeType == MEM_DECOMMIT) return detail::decommit_pages(k, address, *RegionSize, BaseAddress, RegionSize);
    if (*RegionSize != 0) {
        // (keep the existing comment about the game's realloc, 0x0014A2D6)
        return detail::decommit_pages(k, address, *RegionSize, BaseAddress, RegionSize);
    }
    // Size 0 releases the whole reservation, so the base must be its start.
    if (block->base != address) return STATUS_FREE_VM_NOT_AT_BASE;
    size_t total = 0;
    if (!k.arena.release(block->base, detail::ArenaKind::Virtual, &total)) return STATUS_MEMORY_NOT_ALLOCATED;
    *RegionSize = total;
    return STATUS_SUCCESS;
}
```

The old "Partial MEM_RELEASE decommits" comment now reads "...the arena cannot hand out part of a reservation, so the pages are decommitted instead".

4. `NtProtectVirtualMemory`: after computing `start` and `length`, guard at the call site (amendment A7):

```cpp
    detail::KernelState& k = detail::state();
    int old = 0;
    const bool changed = k.arena.contains(reinterpret_cast<void*>(start))
                             ? k.arena.protect(start, length, prot, &old)
                             : xplat_vm_protect(reinterpret_cast<void*>(start), length, prot, &old) != 0;   // the XBE image
    if (!changed) return STATUS_NOT_COMMITTED;
```

5. `NtQueryVirtualMemory`: replace the `xplat_vm_query` line with

```cpp
    detail::KernelState& k = detail::state();
    xplat_vm_region r{};
    // Arena addresses answer from the arena's bookkeeping (spec M4b-D2); anything else (the XBE image) from the OS.
    if (k.arena.contains(BaseAddress)) {
        r = k.arena.query(BaseAddress);
    } else if (!xplat_vm_query(BaseAddress, &r)) {
        return STATUS_INVALID_PARAMETER;
    }
```

and change the AllocationProtect comment: arena reservations now report the protection they were made with (the heap code at 0x00149557 reads only BaseAddress, RegionSize and State).

6. The Mm functions:

```cpp
PVOID XBOXAPI MmAllocateContiguousMemoryEx(...) {
    // (the existing address-limit comment and the Alignment > granularity refusal stay)
    int prot = 0;
    if (!detail::mm_protection("MmAllocateContiguousMemoryEx", ProtectionType, prot)) return nullptr;
    // Page alignment (spec M4b-D2), or the caller's if larger (amendment A7; at most 64 KB, checked above).
    return detail::allocate_mm(NumberOfBytes, std::max<size_t>(Alignment, xplat_vm_page_size()), prot);
}

void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress) {
    if (!detail::state().arena.release(uintptr_t(BaseAddress), detail::ArenaKind::Mm)) {
        detail::log(LogLevel::Error, "MmFreeContiguousMemory(%p): not an allocation of ours", BaseAddress);
    }
}

ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress) {
    const std::optional<detail::ArenaBlockInfo> block = detail::state().arena.block_containing(BaseAddress);
    const bool ours = block && block->kind == detail::ArenaKind::Mm && block->base == uintptr_t(BaseAddress);
    return ours ? ULONG(block->size) : 0;
}

PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect) {
    int prot = 0;
    if (!detail::mm_protection("MmAllocateSystemMemory", Protect, prot)) return nullptr;
    return detail::allocate_mm(NumberOfBytes, xplat_vm_page_size(), prot);
}

ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG /*NumberOfBytes*/) {
    size_t length = 0;
    if (!detail::state().arena.release(uintptr_t(BaseAddress), detail::ArenaKind::Mm, &length)) return 0;
    return ULONG(length / xplat_vm_page_size());   // the number of pages freed
}
```

`MmSetAddressProtect`: keep its checks; replace its last `xplat_vm_protect` call by

```cpp
    detail::KernelState& k = detail::state();
    const bool changed = k.arena.contains(BaseAddress)
                             ? k.arena.protect(uintptr_t(BaseAddress), NumberOfBytes, prot, nullptr)
                             : xplat_vm_protect(BaseAddress, NumberOfBytes, prot, nullptr) != 0;
    if (!changed) detail::warn_once("MmSetAddressProtect", NewProtect, "could not change the protection; left as it was");
```

`MmQueryAddressProtect`:

```cpp
ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress) {
    detail::KernelState& k = detail::state();
    if (k.arena.contains(VirtualAddress)) {
        const int prot = k.arena.page_protection(VirtualAddress);
        return prot < 0 ? 0 : detail::to_xbox_prot(prot);
    }
    xplat_vm_region r{};
    if (!xplat_vm_query(VirtualAddress, &r) || r.state != XPLAT_VM_COMMITTED) return 0;
    return detail::to_xbox_prot(r.prot);
}
```

Add `#include <algorithm>` and `#include <optional>`. Grep for any other use: `grep -rn "k\.pages\|state()\.pages\|PageAllocations" libs host tests` must print nothing (pre-flight P10) (the old test comment in `test_memory.cpp` line ~329 says "PageAllocations owns": change it to "Mm* memory").

- [ ] **Step 7: The reservation first thing in `main()`**

Create `host/guest_arena.h`:

```cpp
#pragma once
// The guest arena's address range (spec M4b-D2): 512 MB at 0x10000000, reserved at the very start of main(), before
// the log, SDL and the GPU driver map anything, so that the same requests get the same addresses on every run.
#include <cstddef>
#include <cstdint>

namespace host {

constexpr uintptr_t kGuestArenaBase = 0x10000000;
constexpr size_t kGuestArenaBytes = size_t(512) << 20;   // up to 0x30000000

struct GuestArenaReservation {
    void* base = nullptr;   // null if not even the fallback could be reserved
    size_t size = 0;
    bool fixed = false;     // at kGuestArenaBase: the only layout deterministic runs accept
};

// The fixed range, or else any free 512 MB below 2 GB (spec M4b-D2's fallback, which keeps normal play working).
GuestArenaReservation reserve_guest_arena();

}  // namespace host
```

Create `host/guest_arena.cpp`:

```cpp
#include "guest_arena.h"

#include <xplat/xplat.h>

namespace host {

GuestArenaReservation reserve_guest_arena() {
    GuestArenaReservation r;
    r.base = xplat_vm_reserve_fixed(reinterpret_cast<void*>(kGuestArenaBase), kGuestArenaBytes);
    r.fixed = r.base != nullptr;
    if (!r.base) r.base = xplat_vm_reserve(nullptr, kGuestArenaBytes, 1);
    r.size = r.base ? kGuestArenaBytes : 0;
    return r;
}

}  // namespace host
```

Add `guest_arena.cpp` to `jsrf_host_core` in `host/CMakeLists.txt`. In `host/main.cpp`, make the first statement of `main()`:

```cpp
    // Spec M4b-D2: before anything else can map memory, so the fixed range is still free.
    const host::GuestArenaReservation arena = host::reserve_guest_arena();
```

and pass it: `return host::boot(*opts, arena, jsrf_xbe_reservation, jsrf_xbe_reservation_end);`. In `boot.h`, add `#include "guest_arena.h"`, the parameter, and to the comment's exit-code list "1 also when no 512 MB below 2 GB could be reserved for the guest arena". In `boot.cpp`, right after the log is initialised:

```cpp
    // The guest arena (spec M4b-D2), reserved by main() before anything else.
    if (!arena.base) return fail("arena: cannot reserve 512 MB below 2 GB for the guest");
    if (!arena.fixed) log::write(log::Level::Warn, "arena: fixed base unavailable, lockstep disabled");
    log::write(log::Level::Info, "arena: %zu MB at %s", arena.size >> 20,
               symbols::hex8(uint32_t(uintptr_t(arena.base))).c_str());
```

and with the kernel config: `kernel_config.arena = xkrnl::GuestArenaRange{arena.base, arena.size};`. (`fail` is defined after the log; move these lines below the `fail` lambda.)

- [ ] **Step 8: Run the tests and see them pass**

`build.ps1 -Preset win-x86-debug -NoTest`, then `build\win-x86-debug\tests\jsrf_tests.exe --test-case="*arena*,*NtQueryVirtualMemory*,*Mm memory*,*explicit-base*,*xplat_vm_reserve_fixed*"` → all pass; then the whole `jsrf_tests.exe` → all pass (the memory, D3D and DSOUND tests now allocate from the arena). `ctest ... -R arena_fixed_base` → passes and prints `arena: fixed at 0x10000000`.

- [ ] **Step 9: A normal boot, and the existing integration tests**

Boot once (as Task 1 Step 3, but without instrumentation, with a fresh `--userdata`, `--run-for 60`, `--input-script tests\integration\inputs\none.txt`) and check the log: `arena: 512 MB at 0x10000000`, no `fixed base unavailable`, `arena: high water ... MB reserved` lines that stay below the survey §8.1 peak plus 16 MB, no `TRAP`/`CRASH`, exit 0. Then run both presets in full (`build.ps1` without `-NoTest`; the x86 run with `-Xbe` includes `integration` and `integration_input`, about 15 minutes): every test passes (criterion 4 for the arena).

- [ ] **Step 10: README and the spec**

`README.md`, in the "Running" section where the start-up log lines are described: "The first log lines include `arena: 512 MB at 0x10000000`: every guest allocation comes from that fixed range, so a run lays memory out the same way every time. If something already occupies it, the log says `arena: fixed base unavailable, lockstep disabled` and the game still runs. Each time the guest's memory passes another 16 MB, a line `arena: high water <n> MB reserved, <m> MB committed, largest request <k> KB` reports it." In the M4b spec, M4b-D2: add amendment A7's three details.

- [ ] **Step 11: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xplat/include/xplat/xplat.h libs/xplat/src/win32/vm.cpp libs/xkrnl/CMakeLists.txt libs/xkrnl/include/xkrnl/kernel.h libs/xkrnl/src/arena.h libs/xkrnl/src/arena.cpp libs/xkrnl/src/kernel_state.h libs/xkrnl/src/kernel.cpp libs/xkrnl/src/low_pool.h libs/xkrnl/src/low_pool.cpp libs/xkrnl/src/mm.h libs/xkrnl/src/mm.cpp host/CMakeLists.txt host/guest_arena.h host/guest_arena.cpp host/main.cpp host/boot.h host/boot.cpp tests/CMakeLists.txt tests/probes/arena_probe.cpp tests/xkrnl/test_arena.cpp tests/xkrnl/test_memory.cpp tests/xplat/test_xplat.cpp README.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Guest arena (M4b-D2): 512 MB at 0x10000000 reserved first in main(); NtAllocateVirtualMemory, Mm* and the low pool allocate first-fit from it, and the memory queries answer from its bookkeeping" -m "Normal mode now lays guest memory out the same way every run. Spec amendment A7 (Mm alignment, explicit bases, addresses outside the arena, test kernels' own arena)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

(If `mm.h` was deleted, use `git rm libs/xkrnl/src/mm.h` instead of adding it.)

---

### Task 4: The virtual clock and the time-source switch

Spec M4b-D3, M4b-D4, §4.1 (`virtual_clock.{h,cpp}`, the `TimeSource` switch), §3 "Time"; survey §2 (T1–T11); amendment A3. This task adds `Config::deterministic`, which creates the clock; the run token (Task 5) is what makes the clock move on its own. Until Task 5 lands, deterministic waits still use host time: nothing outside unit tests turns the mode on before Task 6.

The spec's "`TimeSource` switch in `KernelState`" is the `KernelState::clock` pointer: null in normal mode, and every time function checks it at its call site (`if (k.clock)`), so the real-time and virtual paths share every caller.

**Files:**
- Create: `libs/xkrnl/src/virtual_clock.h`, `libs/xkrnl/src/virtual_clock.cpp`, `tests/xkrnl/test_virtual_clock.cpp`
- Modify: `libs/xkrnl/CMakeLists.txt` (add `src/virtual_clock.cpp`), `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/time_util.h`, `libs/xkrnl/src/ke_time.cpp`, `libs/xkrnl/src/ke_timer_dpc.h`, `libs/xkrnl/src/ke_timer_dpc.cpp`, `libs/xkrnl/src/io_file.h`, `libs/xkrnl/src/io_file.cpp`, `libs/xkrnl/src/io_directory.cpp`, `libs/xkrnl/src/io_info.cpp`, `libs/xapi/src/time.cpp`, `tests/xkrnl/kernel_fixture.h`, `tests/CMakeLists.txt`, `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (A3 into M4b-D4)

**Interfaces:**
- Consumes: `KernelState::data` (the KeTickCount export storage, `data_ordinal::KeTickCount` = 156).
- Produces:
  - `libs/xkrnl/src/virtual_clock.h` (`xkrnl::detail`): `constexpr int64_t kDeterministicEpoch100ns = 126'502'560'000'000'000;` and
    ```cpp
    class VirtualClock {
    public:
        static constexpr uint64_t kReadStepNs = 1'000;
        explicit VirtualClock(volatile uint32_t* tick_count = nullptr);
        uint64_t now_ns() const;
        uint64_t read_ns();             // returns now, then moves the clock kReadStepNs on
        void advance_to(uint64_t ns);   // never backwards
        void advance_by(uint64_t ns);
    };
    ```
  - `KernelState::clock` (`std::unique_ptr<VirtualClock>`, null in normal mode).
  - `time_util.h`: `int64_t system_time_100ns(const KernelState& k);`, `uint64_t ticks_from_now_100ns(const KernelState& k, int64_t timeout);`, `uint64_t read_virtual_ns(KernelState& k);` (deterministic mode only; Task 5 restricts the step to the token holder).
  - `TimerQueue`: `std::optional<uint64_t> earliest_due_100ns();`, `bool has_queued_dpcs();` (pre-flight P7), `void service(ThreadContext& self, uint64_t now_100ns);`; `run_queued_dpcs` restores the IRQL it raised from (pre-flight P20).
  - `io_file.h`: `LARGE_INTEGER file_time(const KernelState& k, int64_t unix_ns);`.
  - `kernel.h`: `Config::deterministic` (bool, default false), `Config::paced` (bool, default true), `std::optional<uint64_t> Kernel::virtual_time_ns() const;`, free functions `std::optional<uint64_t> read_virtual_clock_ns();` (a guest read: steps the clock) and `std::optional<uint64_t> virtual_clock_now_ns();` (the clock without moving it; Task 6's `vblank_counter_read`, pre-flight P2), namespace `xkrnl`.
  - `tests/xkrnl/kernel_fixture.h`: `explicit KernelFixture(xkrnl::HostHooks hooks = {}, bool deterministic = false);` (sets `paced = false`).

- [ ] **Step 1: Write the failing tests**

In `tests/xkrnl/kernel_fixture.h`, change the constructor to:

```cpp
    // deterministic: spec M4b-D3's mode (virtual clock, run token). Never paced: a test must not sleep for pacing.
    explicit KernelFixture(xkrnl::HostHooks hooks = {}, bool deterministic = false) {
        root = std::filesystem::temp_directory_path() / ("xkrnl_test_" + std::to_string(std::random_device{}()));
        std::filesystem::create_directories(root / "data");
        std::filesystem::create_directories(root / "userdata");
        xkrnl::Config config;
        config.data_dir = utf8(root / "data");
        config.userdata_dir = utf8(root / "userdata");
        config.deterministic = deterministic;
        config.paced = false;
        kernel = std::make_unique<xkrnl::Kernel>(std::move(config), hooks);
        kernel->make_current();
    }
```

Create `tests/xkrnl/test_virtual_clock.cpp`:

```cpp
// The virtual clock (spec M4b-D4; plan Task 4): one clock in the kernel feeds every time source the guest can read in
// deterministic mode. The reads that step the clock are made on a guest thread, which (from Task 5 on) holds the run
// token; the test's main thread only waits for it.
#include <doctest/doctest.h>
#include <xapi/time.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstdint>
#include <optional>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"
#include "virtual_clock.h"

using namespace xkrnl;

TEST_CASE("the virtual clock moves only when told to, and a read steps it by 1 us (spec M4b-D4)") {
    volatile uint32_t tick = 0xFFFFFFFF;
    detail::VirtualClock clock(&tick);
    CHECK(clock.now_ns() == 0);
    CHECK(tick == 0);              // KeTickCount is written from the start
    CHECK(clock.read_ns() == 0);   // a read returns the time, then steps
    CHECK(clock.read_ns() == 1000);
    CHECK(clock.now_ns() == 2000);
    clock.advance_to(5'000'000);
    CHECK(clock.now_ns() == 5'000'000);
    CHECK(tick == 5);              // milliseconds
    clock.advance_to(1'000);       // never backwards
    CHECK(clock.now_ns() == 5'000'000);
    clock.advance_by(999'999);
    CHECK(clock.now_ns() == 5'999'999);
    CHECK(tick == 5);              // whole milliseconds only
    clock.advance_by(1);
    CHECK(tick == 6);
}

TEST_CASE("the deterministic epoch is 2001-11-15 00:00 UTC in Xbox system time (spec M4b-D4)") {
    // 1970-01-01 to 2001-01-01 is 31 years with 8 leap days (1972 ... 2000) = 11323 days; Jan-Oct 2001 are 304 days
    // and 14 more reach Nov 15: 11641 days.
    CHECK(detail::kDeterministicEpoch100ns == detail::kUnixEpochIn100ns + int64_t(11641) * 86400 * 10'000'000);
    CHECK(detail::kDeterministicEpoch100ns == 126'502'560'000'000'000);
}

namespace {

struct ClockReadings {
    uint64_t interrupt[4] = {};
    int64_t qpc = 0;
    int64_t system = 0;
};
ClockReadings g_readings;

void XBOXAPI read_every_clock(PVOID) {
    ClockReadings& r = g_readings;
    r.interrupt[0] = KeQueryInterruptTime();   // at 0
    r.interrupt[1] = KeQueryInterruptTime();   // 1 us later: 10 in 100 ns units
    xapi::QueryPerformanceCounter(&r.qpc);     // at 2 us
    r.interrupt[2] = KeQueryInterruptTime();   // at 3 us
    LARGE_INTEGER now{};
    KeQuerySystemTime(&now);                   // at 4 us; system time does not step
    r.system = now.QuadPart;
    KeStallExecutionProcessor(5000);           // 5 ms of virtual time, no host wait
    r.interrupt[3] = KeQueryInterruptTime();   // at 5,004 us
}

int g_dpc_runs = 0;
KIRQL g_dpc_irql = 0;
uint32_t g_dpc_system_time_low = 0;

void XBOXAPI count_dpc(KDPC*, PVOID, PVOID argument1, PVOID) {
    ++g_dpc_runs;
    g_dpc_irql = detail::current_thread().kpcr[kpcr_off::Irql];
    g_dpc_system_time_low = uint32_t(uintptr_t(argument1));
}

}  // namespace

TEST_CASE("in deterministic mode every guest time source reads the virtual clock (spec M4b-D4)") {
    KernelFixture f({}, /*deterministic=*/true);
    g_readings = {};
    HANDLE thread = nullptr;
    REQUIRE(PsCreateSystemThreadEx(&thread, 0, 0, 0, nullptr, &read_every_clock, nullptr, FALSE, FALSE, nullptr) ==
            STATUS_SUCCESS);
    LARGE_INTEGER five_seconds = relative_ms(5000);
    REQUIRE(NtWaitForSingleObject(thread, FALSE, &five_seconds) == STATUS_WAIT_0);
    NtClose(thread);
    CHECK(g_readings.interrupt[0] == 0);
    CHECK(g_readings.interrupt[1] == 10);
    CHECK(g_readings.qpc == 1466);   // 2000 ns at 733,333,333 Hz is 1466.67 ticks, rounded down
    CHECK(g_readings.interrupt[2] == 30);
    CHECK(g_readings.system == detail::kDeterministicEpoch100ns + 40);
    CHECK(g_readings.interrupt[3] == 50'040);
    // KeTickCount follows the clock (5.005 ms now); no 1 ms thread writes it.
    CHECK(*static_cast<volatile uint32_t*>(f.kernel->data_export(156)) == 5);
    CHECK(f.kernel->virtual_time_ns() == std::optional<uint64_t>(5'005'000));
}

TEST_CASE("in deterministic mode no thread expires timers: service() does, at the clock's time (spec M4b-D4, D5)") {
    KernelFixture f({}, /*deterministic=*/true);
    f.kernel->start_services();   // starts nothing in deterministic mode
    g_dpc_runs = 0;
    detail::KernelState& k = detail::state();
    KTIMER timer;
    KDPC dpc;
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeInitializeDpc(&dpc, &count_dpc, nullptr);
    KeSetTimer(&timer, relative_ms(4), &dpc);
    CHECK(k.timers.earliest_due_100ns() == std::optional<uint64_t>(40'000));   // the clock is at 0
    xplat_sleep_ns(20'000'000);   // 20 ms of host time pass, but no timer thread runs
    k.timers.service(detail::current_thread(), detail::interrupt_time_100ns(k));
    CHECK(g_dpc_runs == 0);
    CHECK(timer.Header.SignalState == 0);
    k.clock->advance_to(4'000'000);
    k.timers.service(detail::current_thread(), detail::interrupt_time_100ns(k));
    CHECK(g_dpc_runs == 1);
    CHECK(g_dpc_irql == DISPATCH_LEVEL);
    CHECK(timer.Header.SignalState == 1);
    // SystemArgument1 is the low dword of the system time at expiry: the epoch plus 4 ms.
    CHECK(g_dpc_system_time_low == uint32_t(uint64_t(detail::kDeterministicEpoch100ns + 40'000)));
    CHECK_FALSE(k.timers.earliest_due_100ns().has_value());
}

TEST_CASE("in deterministic mode every file reports the epoch as its times (amendment A3)") {
    KernelFixture f({}, /*deterministic=*/true);
    write_host_file(f.root / "userdata" / "hdd" / "times.txt", "x");
    XPath p("\\Device\\Harddisk0\\Partition1\\times.txt");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN, FILE_SYNCHRONOUS_IO_NONALERT) ==
            STATUS_SUCCESS);
    FILE_NETWORK_OPEN_INFORMATION info{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &info, sizeof info, FileNetworkOpenInformation) == STATUS_SUCCESS);
    CHECK(info.CreationTime.QuadPart == detail::kDeterministicEpoch100ns);
    CHECK(info.LastAccessTime.QuadPart == detail::kDeterministicEpoch100ns);
    CHECK(info.LastWriteTime.QuadPart == detail::kDeterministicEpoch100ns);
    CHECK(info.ChangeTime.QuadPart == detail::kDeterministicEpoch100ns);
    NtClose(h);
}

TEST_CASE("in normal mode there is no virtual clock and the QPC replacement reads host time") {
    KernelFixture f;
    CHECK(detail::state().clock == nullptr);
    CHECK_FALSE(read_virtual_clock_ns().has_value());
    CHECK_FALSE(f.kernel->virtual_time_ns().has_value());
    int64_t a = 0, b = 0;
    xapi::QueryPerformanceCounter(&a);
    xplat_sleep_ns(2'000'000);
    xapi::QueryPerformanceCounter(&b);
    CHECK(b - a >= 1'400'000);   // at least 2 ms at 733 MHz, minus rounding: host time moved it
}
```

Add `xkrnl/test_virtual_clock.cpp` to the kernel tests' `target_sources` in `tests/CMakeLists.txt`.

- [ ] **Step 2: Run the build to see it fail**

`build.ps1 -Preset win-x86-debug -NoTest`. Expected: compile errors (`virtual_clock.h`, `Config::deterministic`, `KernelState::clock`, `earliest_due_100ns`, `read_virtual_clock_ns` do not exist).

- [ ] **Step 3: The clock**

Create `libs/xkrnl/src/virtual_clock.h`:

```cpp
#pragma once
// The virtual clock of deterministic mode (spec M4b-D4). It replaces host time for everything the guest can read:
// interrupt time, KeQueryInterruptTime, the QPC replacement (xapi), KeTickCount, system time (from a fixed epoch),
// dispatcher deadlines, KTIMER/DPC expiry and KeStallExecutionProcessor (survey §2, T1-T11). It moves only:
//   (a) when no guest thread can run, to the earliest pending deadline (the run token does this, Task 5), and
//   (b) by kReadStepNs on every guest-visible read, so the guest's QPC-bounded spins (CRI 0x001415E5, 0x00141640;
//       survey §2) end.
// Only the run token's holder moves it; other host threads only read it (amendment A5), hence the atomic.
#include <atomic>
#include <cstdint>

namespace xkrnl::detail {

// 2001-11-15 00:00:00 UTC in Xbox system time, 100 ns units since 1601-01-01 (spec M4b-D4's epoch): 11641 days after
// 1970-01-01 (1,005,782,400 s), plus kUnixEpochIn100ns.
constexpr int64_t kDeterministicEpoch100ns = 126'502'560'000'000'000;

class VirtualClock {
public:
    static constexpr uint64_t kReadStepNs = 1'000;   // spec M4b-D4 (b): 1 us per read

    // `tick_count` is KeTickCount's storage (a data export the guest reads directly); it is written whenever the
    // clock moves, with whole milliseconds, instead of by a 1 ms thread.
    explicit VirtualClock(volatile uint32_t* tick_count = nullptr);

    uint64_t now_ns() const { return now_.load(); }
    uint64_t read_ns();             // a guest-visible read: the time now; then the clock moves kReadStepNs on
    void advance_to(uint64_t ns);   // an earlier value is ignored: the clock never goes back
    void advance_by(uint64_t ns);

private:
    void store(uint64_t ns);
    std::atomic<uint64_t> now_{0};
    volatile uint32_t* tick_count_;
};

}  // namespace xkrnl::detail
```

Create `libs/xkrnl/src/virtual_clock.cpp`:

```cpp
#include "virtual_clock.h"

namespace xkrnl::detail {

VirtualClock::VirtualClock(volatile uint32_t* tick_count) : tick_count_(tick_count) {
    store(0);
}

uint64_t VirtualClock::read_ns() {
    const uint64_t now = now_.load();
    store(now + kReadStepNs);
    return now;
}

void VirtualClock::advance_to(uint64_t ns) {
    if (ns > now_.load()) store(ns);
}

void VirtualClock::advance_by(uint64_t ns) {
    store(now_.load() + ns);
}

void VirtualClock::store(uint64_t ns) {
    now_.store(ns);
    // KeTickCount is milliseconds since boot; an aligned 32-bit store is atomic on x86, as in TickCounter::run.
    if (tick_count_) *tick_count_ = uint32_t(ns / 1'000'000);
}

}  // namespace xkrnl::detail
```

- [ ] **Step 4: The config, the state and the kernel's public functions**

In `kernel.h`'s `Config`, after `arena`:

```cpp
    // Deterministic mode (spec M4b-D3): the virtual clock (M4b-D4) and the run token (M4b-D5). Off: the host-timed
    // kernel of M2-M4a, unchanged.
    bool deterministic = false;
    // Deterministic mode only. true: before each clock move the moving thread sleeps until host time has caught up, so
    // a run is watchable (spec M4b §4.2 "Pacing"); false (--unpaced): virtual time runs as fast as the host computes.
    bool paced = true;
```

In `class Kernel`:

```cpp
    // Deterministic mode: the virtual clock in nanoseconds since the kernel started (read without moving it); nullopt
    // in normal mode. The render loop counts --run-for with it (plan ruling R10).
    std::optional<uint64_t> virtual_time_ns() const;
```

After `class Kernel`:

```cpp
// For the QPC replacement (xapi, spec M4b-D4): in deterministic mode, a guest-visible read of the current kernel's
// virtual clock in nanoseconds (it moves the clock 1 us on when the token holder reads, amendment A5); nullopt in normal
// mode or with no current kernel.
std::optional<uint64_t> read_virtual_clock_ns();
// The current kernel's virtual clock without moving it (host code that must not step it); nullopt like above.
std::optional<uint64_t> virtual_clock_now_ns();
```

In `kernel_state.h`, include `<memory>` and `"virtual_clock.h"`, and add as the **last** member of `KernelState`:

```cpp
    // Deterministic mode only (spec M4b-D4); null in normal mode, which is how every time function tells the modes
    // apart. Declared last: destroyed first, after ~Kernel has waited for every guest thread.
    std::unique_ptr<VirtualClock> clock;
```

In `kernel.cpp`, the `KernelState` constructor body gains:

```cpp
    if (config.deterministic) {
        clock = std::make_unique<VirtualClock>(static_cast<volatile uint32_t*>(data.get(data_ordinal::KeTickCount)));
    }
```

`Kernel::start_services` gains, first:

```cpp
    // Deterministic mode starts neither thread: the virtual clock writes KeTickCount when it moves, and timers expire
    // and DPCs run on the thread that moves the clock (spec M4b-D4, D5).
    if (state_->clock) return;
```

and add:

```cpp
std::optional<uint64_t> Kernel::virtual_time_ns() const {
    if (!state_->clock) return std::nullopt;
    return state_->clock->now_ns();
}

std::optional<uint64_t> read_virtual_clock_ns() {
    detail::KernelState* k = detail::state_or_null();
    if (!k || !k->clock) return std::nullopt;
    return detail::read_virtual_ns(*k);
}

std::optional<uint64_t> virtual_clock_now_ns() {
    detail::KernelState* k = detail::state_or_null();
    if (!k || !k->clock) return std::nullopt;
    return k->clock->now_ns();
}
```

(`kernel.cpp` needs `#include "time_util.h"`.)

- [ ] **Step 5: The time functions**

`time_util.h`: keep the existing inline functions (normal mode) and add, after the `struct KernelState;` declaration:

```cpp
// The guest's system time: in deterministic mode the epoch (2001-11-15, spec M4b-D4) plus virtual interrupt time,
// otherwise system_time_100ns().
int64_t system_time_100ns(const KernelState& k);
// ticks_from_now_100ns against system_time_100ns(k), for absolute timeouts in either mode.
uint64_t ticks_from_now_100ns(const KernelState& k, int64_t timeout);
// Deterministic mode only: a guest-visible clock read (KeQueryInterruptTime, QPC), which moves the clock 1 us on.
uint64_t read_virtual_ns(KernelState& k);
```

`ke_time.cpp`, in `namespace detail`:

```cpp
uint64_t interrupt_time_100ns(const KernelState& k) {
    if (k.clock) return k.clock->now_ns() / 100;   // spec M4b-D4: the kernel's own reads never step the clock
    return (xplat_monotonic_ns() - k.boot_ns) / 100;
}

int64_t system_time_100ns(const KernelState& k) {
    if (k.clock) return kDeterministicEpoch100ns + int64_t(k.clock->now_ns() / 100);
    return system_time_100ns();
}

uint64_t ticks_from_now_100ns(const KernelState& k, int64_t timeout) {
    if (timeout < 0) return uint64_t(0) - uint64_t(timeout);   // relative: as ticks_from_now_100ns(int64_t)
    const int64_t remaining = timeout - system_time_100ns(k);
    return remaining <= 0 ? 0 : uint64_t(remaining);
}

uint64_t read_virtual_ns(KernelState& k) {
    return k.clock->read_ns();
}
```

and the exported functions:

```cpp
void XBOXAPI KeQuerySystemTime(LARGE_INTEGER* CurrentTime) {
    CurrentTime->QuadPart = detail::system_time_100ns(detail::state());
}

uint64_t XBOXAPI KeQueryInterruptTime() {
    detail::KernelState& k = detail::state();
    if (k.clock) return detail::read_virtual_ns(k) / 100;   // spec M4b-D4 (b): a guest read steps the clock
    return detail::interrupt_time_100ns(k);
}

void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds) {
    detail::KernelState& k = detail::state();
    if (k.clock) {
        // Spec M4b-D4: a stall moves virtual time on by its length instead of busy-waiting on the host clock.
        k.clock->advance_by(uint64_t(MicroSeconds) * 1000);
        return;
    }
    // A busy-wait, like the Xbox's: callers use it for short hardware delays and expect no reschedule.
    const uint64_t end = xplat_monotonic_ns() + uint64_t(MicroSeconds) * 1000;
    while (xplat_monotonic_ns() < end) {
    }
}
```

(`ke_time.cpp` includes `"virtual_clock.h"` through `kernel_state.h`.)

- [ ] **Step 6: Timers on demand**

`ke_timer_dpc.h`, in `class TimerQueue`'s public part:

```cpp
    // Deterministic mode (spec M4b-D4, D5) has no timer thread: the thread that moves the clock asks for the earliest
    // due time, then calls service() at the new time. service() expires what is due and runs the queued DPCs on
    // `self` at DISPATCH_LEVEL. Call it with no kernel lock held and below DISPATCH_LEVEL (it raises; lock order).
    std::optional<uint64_t> earliest_due_100ns();   // nullopt when no timer is armed
    bool has_queued_dpcs();                          // a DPC is waiting to run (pre-flight P7)
    void service(ThreadContext& self, uint64_t now_100ns);
```

(include `<optional>`). `ke_timer_dpc.cpp`:

```cpp
std::optional<uint64_t> TimerQueue::earliest_due_100ns() {
    xplat_mutex_lock(lock_);
    std::optional<uint64_t> earliest;
    for (const KTIMER* t : timers_) {
        if (!earliest || t->DueTime < *earliest) earliest = t->DueTime;
    }
    xplat_mutex_unlock(lock_);
    return earliest;
}

bool TimerQueue::has_queued_dpcs() {
    xplat_mutex_lock(lock_);
    const bool queued = !dpcs_.empty();
    xplat_mutex_unlock(lock_);
    return queued;
}

void TimerQueue::service(ThreadContext& self, uint64_t now_100ns) {
    xplat_mutex_lock(lock_);
    expire_due_timers(now_100ns);
    const bool dpcs_waiting = !dpcs_.empty();
    xplat_mutex_unlock(lock_);
    if (dpcs_waiting) run_queued_dpcs(self);
}
```

`run_queued_dpcs` (pre-flight P20): `service()` now runs on guest threads, which may be at APC_LEVEL, so it restores the IRQL it raised from instead of lowering to PASSIVE_LEVEL. The timer/DPC thread is always at PASSIVE_LEVEL, so normal mode does not change:

```cpp
    const KIRQL old_irql = raise_irql(self, DISPATCH_LEVEL);
    ...   // the round of DPCs, unchanged
    lower_irql(self, old_irql);
```

In `due_interrupt_time`, use `ticks_from_now_100ns(k, due)` (same value in normal mode); in `expire_due_timers`, the DPC's system time becomes `uint64_t(system_time_100ns(k_))`.

- [ ] **Step 7: File times and the QPC replacement**

`io_file.h`, next to `xbox_time`:

```cpp
// A host file time for the guest: xbox_time(unix_ns), or in deterministic mode the epoch for every file (spec M4b-D4,
// amendment A3), so a run does not depend on when the files were written.
LARGE_INTEGER file_time(const KernelState& k, int64_t unix_ns);
```

`io_file.cpp`:

```cpp
LARGE_INTEGER file_time(const KernelState& k, int64_t unix_ns) {
    if (k.clock) {
        LARGE_INTEGER epoch;
        epoch.QuadPart = kDeterministicEpoch100ns;
        return epoch;
    }
    return xbox_time(unix_ns);
}
```

Replace the three `xbox_time(info.*_ns)` calls in `io_directory.cpp`'s `fill_entry` and the three in `io_info.cpp`'s `facts_of` with `file_time(state(), info.*_ns)`.

`libs/xapi/src/time.cpp` (include `<optional>` and `<xkrnl/kernel.h>`):

```cpp
int32_t XBOXAPI QueryPerformanceCounter(int64_t* count) {
    // Deterministic mode (spec M4b-D4): the kernel's virtual clock, on the same 733,333,333 Hz scale.
    if (const std::optional<uint64_t> virtual_ns = xkrnl::read_virtual_clock_ns()) {
        *count = int64_t(performance_ticks_from_ns(*virtual_ns));
        return 1;
    }
    *count = int64_t(performance_ticks_from_ns(xplat_monotonic_ns()));
    return 1;
}
```

- [ ] **Step 8: Run the tests and see them pass**

`build.ps1 -Preset win-x86-debug -NoTest`, then `jsrf_tests.exe --test-case="*virtual clock*,*deterministic*,*epoch*,*normal mode there is no virtual clock*"` → pass; then the whole `jsrf_tests.exe` → pass.

- [ ] **Step 9: Both presets, the spec, commit**

Both presets in full (`win-x86-debug` with `-Xbe`, `win-x64-debug`); `integration` and `integration_input` still pass (normal mode). In the M4b spec, M4b-D4: "File times report the epoch in deterministic mode, for every file the kernel reports (D: and the partitions; amendment A3)".

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl/CMakeLists.txt libs/xkrnl/include/xkrnl/kernel.h libs/xkrnl/src/virtual_clock.h libs/xkrnl/src/virtual_clock.cpp libs/xkrnl/src/kernel_state.h libs/xkrnl/src/kernel.cpp libs/xkrnl/src/time_util.h libs/xkrnl/src/ke_time.cpp libs/xkrnl/src/ke_timer_dpc.h libs/xkrnl/src/ke_timer_dpc.cpp libs/xkrnl/src/io_file.h libs/xkrnl/src/io_file.cpp libs/xkrnl/src/io_directory.cpp libs/xkrnl/src/io_info.cpp libs/xapi/src/time.cpp tests/xkrnl/kernel_fixture.h tests/xkrnl/test_virtual_clock.cpp tests/CMakeLists.txt docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Virtual clock (M4b-D4): Config::deterministic gives the kernel one clock that interrupt time, KeQueryInterruptTime, QPC, KeTickCount, system time, KeStall, timers and file times read" -m "Timers expire and DPCs run on demand (TimerQueue::service) instead of on a host thread; normal mode keeps host time. Spec amendment A3 (epoch for every file time)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 5: The run token

Spec M4b-D5, §4.2 (run token semantics), M4b-D7 (synchronous I/O as a tested invariant), §1 criterion 6; survey §3, §5, §7.3; rulings R3, R4, R12, R13; amendments A5, A6, A11, A12, A13; pre-flight rulings P1, P5, P6, P7, P16, P17, P19, P20. The riskiest task: read the state machine and the lock rules below before writing any code.

**The state machine** (per participant, `ThreadContext::token.state`; every transition happens with the dispatcher lock held):

| From | Event | To | Where |
|---|---|---|---|
| (new) | created, not suspended | Ready (back of the order) | `PsCreateSystemThreadEx`, `start_entry_thread` → `add_locked` |
| (new) | created suspended | Suspended | same |
| Ready | chosen as the next holder | Running | `hand_to_locked` |
| Running | waits and nothing satisfies it yet | Blocked (objects, APC flag, virtual deadline recorded) | `Dispatcher::wait_with_token` → `block_locked` |
| Running | suspends itself | Suspended | `NtSuspendThread(self)` → `suspend_self_locked` |
| Running | a zero-length delay below DISPATCH_LEVEL while a ready thread of equal or higher priority exists (due timers and DPCs run first) | Ready (back) | `wait_with_token` → `yield_locked` (A13, P5) |
| Running | readies a strictly higher-priority thread, at a preemption point, below DISPATCH_LEVEL | Ready (front) | `preempt_point` (A6) |
| Running | thread ends | Exited (removed from the list); the token is unheld until its context is freed | `finish_guest_thread` → `exit_choose_locked`, then `destroy`, then `exit_hand_on_locked` (P1) |
| Blocked | an object it waits on is signaled (`set_event`, `signal`, thread exit) | Ready | `signaled_locked` (kernel-thread-id order) |
| Blocked | a user APC is queued and its wait is alertable user-mode | Ready | `apc_queued_locked` |
| Blocked | the clock reaches its deadline | Ready | `ready_timed_out_locked` (id order) |
| Suspended | suspend count reaches 0 | Ready | `NtResumeThread` → `resumed_locked` |
| Ready (not started) | `NtSuspendThread` before its start | Suspended | `suspended_before_start_locked` |

A Ready thread that wakes re-checks its wait once it holds the token (the existing loop in `wait`), and blocks again if another thread consumed the object first.

**Choosing the next holder** (`wait_for_ready_locked`, when the holder stops running): loop { let go of the dispatcher lock; run what is due (expired timers, queued DPCs) on this thread at DISPATCH_LEVEL; take the lock; if a thread is Ready, return it (highest `base_priority`, then lowest ready order, then lowest kernel thread id); else take the earliest deadline of a Blocked wait; let go of the lock; if a DPC is still queued (a DPC queued another, P7), go round again; take the earliest armed timer's due time too; if there is no deadline at all, return none; else pace (paced mode), move the clock to it, take the lock and ready the timed-out waits }. A blocking or suspending holder (`schedule_locked`) then hands the token to the thread returned, or goes idle (deadlock if guest threads remain, A11; the log line and the hook run without the lock, P6), and sleeps until it holds the token again.

**Exit** (pre-flight P1, load-bearing): an exiting thread must free its pool blocks (its context, TLS area, and its reference on the thread object) before any other thread runs, because LowPool is first fit and the next holder's first allocations (D3D headers, XInput handles, DirectSound objects, KTHREADs) end up in hashed game memory. So `finish_guest_thread` does, in deterministic mode: (1) with the lock, signal the thread object, `exit_choose_locked(t)`: the token becomes unheld, `handing_over_` stops `make_ready_locked` from handing out the idle token, and `wait_for_ready_locked(t)` runs due timers and DPCs on `t` and moves the clock until a thread is ready or nothing is scheduled; (2) unlock, unbind, `destroy(&t)`; (3) lock, `exit_hand_on_locked()`: pick `best_ready_locked()` again and hand the token on, or go idle; (4) unlock, `guest_thread_exited()`.

**Progress** (pre-flight P5): only blocking and exit hand-offs and clock moves increment the watchdog's progress counter; yield (A13) and preemption (A6) hand-offs do not, so two threads ping-ponging with `Sleep(0)` still trip the watchdog.

**Locks:** the token's state is guarded by the dispatcher lock (ruling R3). `wait_for_ready_locked` lets go of it before `TimerQueue::service` (which takes the timer-queue lock and raises to DISPATCH_LEVEL, taking the dispatch lock: AGENTS lock order dispatch → timer queue → dispatcher), and before pacing. Guest code (DPC routines, APCs) never runs under the dispatcher lock. `preempt_point` takes the lock itself, so it is called with no kernel lock held, which rules out `complete_io` (it runs under the file object's host mutex: ruling R13). A parked participant sleeps on its own `wake` with the dispatcher lock (`Dispatcher::park_locked`), exactly as `sleep_locked` does, and is never in `waiters_`.

**Outside threads** (ruling R3): adopted host threads keep the normal-mode paths. In jsrf.exe none calls into the kernel once the guest runs (the render loop only reads the clock through QPC, which then does not step, A5).

**Files:**
- Create: `libs/xkrnl/src/run_token.h`, `libs/xkrnl/src/run_token.cpp`, `tests/xkrnl/test_run_token.cpp`
- Modify: `libs/xkrnl/CMakeLists.txt` (add `src/run_token.cpp`), `libs/xkrnl/include/xkrnl/kernel.h`, `libs/xkrnl/src/kernel_state.h`, `libs/xkrnl/src/kernel.cpp`, `libs/xkrnl/src/thread_context.h`, `libs/xkrnl/src/ke_dispatcher.h`, `libs/xkrnl/src/ke_dispatcher.cpp`, `libs/xkrnl/src/ke_time.cpp`, `libs/xkrnl/src/ps_thread.cpp`, `libs/xkrnl/src/rtl_critical_section.cpp`, `libs/xkrnl/src/io_file.cpp`, `tests/CMakeLists.txt`, `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (A5, A6, A11, A12, A13 into M4b-D4, D5, §4.2)

**Interfaces:**
- Consumes: `VirtualClock`, `KernelState::clock`, `TimerQueue::earliest_due_100ns` / `has_queued_dpcs` / `service`, `system_time_100ns(k)`, `ticks_from_now_100ns(k, t)`, `read_virtual_ns(k)` (Task 4).
- Produces:
  - `libs/xkrnl/src/run_token.h` (`xkrnl::detail`): `enum class TokenState`, `struct BlockedWait`, `struct TokenSlot` (member `token` of `ThreadContext`), `struct TokenProgress`, `class RunToken` with: `participates`, `is_holder`, `progress`, `add_locked`, `forget_locked`, `wait_for_turn_locked`, `block_locked`, `yield_locked`, `suspend_self_locked`, `exit_choose_locked`, `exit_hand_on_locked`, `signaled_locked`, `apc_queued_locked`, `resumed_locked`, `suspended_before_start_locked`, `describe_threads_locked`, `preempt_point` (signatures in Step 3).
  - `KernelState::token` (`std::unique_ptr<RunToken>`, deterministic mode only); `Dispatcher::attach_token(RunToken*)`, `Dispatcher::park_locked(ThreadContext&)`; `detail::set_event_by_handle(KernelState&, HANDLE, LONG*)`.
  - `kernel.h`: `HostHooks::lockstep_failed` (`void (*)(const char* message)`, default null); `struct LockstepProgress { uint64_t progress; bool has_holder; bool pacing; uint32_t holder_id; uint64_t holder_host_thread; };` `std::optional<LockstepProgress> Kernel::lockstep_progress() const;` (Task 6's watchdog).
  - Log line: `lockstep: deadlock (no guest thread can run and nothing is scheduled): thread <id> <state>[ (until <us> us)| (no deadline)], ...` (Error).

- [ ] **Step 1: Write the failing tests**

Create `tests/xkrnl/test_run_token.cpp`:

```cpp
// The run token (spec M4b-D5, §4.2; plan Task 5). Each scenario starts a root guest thread from the test's main thread,
// which stays outside the token (plan ruling R3) and only waits, in host time, for the root to end. The root creates
// the other threads, so the order in which they run is decided by the token alone. Every scenario's trace is checked
// against an order worked out by hand from the rules, and the ordering scenarios are repeated 50 times: real host
// threads run them, and the trace must not depend on how the host schedules them.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
#include <xkrnl/kpcr.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;

namespace {

// Guest-thread functions use CHECK, never REQUIRE: a REQUIRE throws, and an exception must not leave a guest thread.
std::mutex g_trace_lock;
std::vector<std::string> g_trace;

void trace(const std::string& what) {
    std::lock_guard<std::mutex> guard(g_trace_lock);
    g_trace.push_back(what);
}

// Virtual milliseconds, read without moving the clock (the scenarios' delays are whole milliseconds).
uint64_t virtual_ms() {
    return detail::state().clock->now_ns() / 1'000'000;
}

HANDLE start(PKSTART_ROUTINE routine, PVOID context = nullptr, bool suspended = false) {
    HANDLE h = nullptr;
    CHECK(PsCreateSystemThreadEx(&h, 0, 0, 0, nullptr, routine, context, suspended ? TRUE : FALSE, FALSE, nullptr) ==
          STATUS_SUCCESS);
    return h;
}

// KeSetBasePriorityThread takes the thread object; a thread that has not started yet keeps the value for its start.
void set_priority(HANDLE thread, LONG priority) {
    detail::KernelState& k = detail::state();
    void* body = nullptr;
    // The kernel's own lookup (any object type), as NtWaitForMultipleObjectsEx does.
    if (k.ob.reference_by_handle(thread, nullptr, &body) != STATUS_SUCCESS) {
        CHECK_MESSAGE(false, "no thread object behind the handle");
        return;
    }
    KeSetBasePriorityThread(body, priority);
    k.ob.dereference(body);
}

void set_own_priority(LONG priority) {
    KeSetBasePriorityThread(detail::current_thread().kthread, priority);
}

void delay_ms(int64_t ms) {
    LARGE_INTEGER interval = relative_ms(ms);
    KeDelayExecutionThread(kKernelMode, FALSE, &interval);
}

void wait_all(std::vector<HANDLE> handles) {
    NtWaitForMultipleObjectsEx(ULONG(handles.size()), handles.data(), WaitAll, kKernelMode, FALSE, nullptr);
    for (HANDLE h : handles) NtClose(h);
}

// Runs `root` as the first guest thread of a fresh deterministic kernel and returns what the threads traced.
std::vector<std::string> run_scenario(PKSTART_ROUTINE root, HostHooks hooks = {}) {
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
    }
    KernelFixture f(hooks, /*deterministic=*/true);
    HANDLE h = start(root);
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    CHECK(NtWaitForSingleObject(h, FALSE, &ten_seconds) == STATUS_WAIT_0);
    NtClose(h);
    std::lock_guard<std::mutex> guard(g_trace_lock);
    return g_trace;
}

// ---- Scenario: delays. A, B and C (created in that order, equal priority) trace and sleep 3, 2 and 5 ms, three times.
struct Sleeper {
    const char* name;
    int64_t step_ms;
};
const Sleeper kSleepers[] = {{"A", 3}, {"B", 2}, {"C", 5}};

void XBOXAPI sleeper(PVOID context) {
    const auto* s = static_cast<const Sleeper*>(context);
    for (int i = 0; i < 3; ++i) {
        trace(std::string(s->name) + "@" + std::to_string(virtual_ms()));
        delay_ms(s->step_ms);
    }
}

void XBOXAPI sleepers_root(PVOID) {
    std::vector<HANDLE> h;
    for (const Sleeper& s : kSleepers) h.push_back(start(&sleeper, const_cast<Sleeper*>(&s)));
    wait_all(h);
}

// ---- Scenario: priorities. The root raises itself above all, then creates L (-2), M (0) and H (2) and waits.
void XBOXAPI named(PVOID context) {
    trace(static_cast<const char*>(context));
}

void XBOXAPI priorities_root(PVOID) {
    set_own_priority(16);   // above the three: no preemption while it creates them
    std::vector<HANDLE> h = {start(&named, const_cast<char*>("L")), start(&named, const_cast<char*>("M")),
                             start(&named, const_cast<char*>("H"))};
    set_priority(h[0], -2);
    set_priority(h[1], 0);
    set_priority(h[2], 2);
    wait_all(h);
}

// ---- Scenario: preemption. W (priority 2) waits on an event the root (0) sets.
HANDLE g_event = nullptr;

void XBOXAPI event_waiter(PVOID context) {
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace(std::string(static_cast<const char*>(context)) + ":woke");
}

void XBOXAPI preemption_root(PVOID) {
    CHECK(NtCreateEvent(&g_event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    HANDLE w = start(&event_waiter, const_cast<char*>("W"));
    set_priority(w, 2);
    delay_ms(1);   // W runs and blocks on the event
    trace("root:set");
    NtSetEvent(g_event, nullptr);   // readies W, which outranks the root: it runs before NtSetEvent returns
    trace("root:after");
    wait_all({w});
    NtClose(g_event);
}

// ---- Scenario: one signal, three waiters of equal priority: readied in kernel-thread-id order, and no preemption.
void XBOXAPI late_waiter(PVOID context) {
    const char* name = static_cast<const char*>(context);
    delay_ms(name[1] == '1' ? 3 : name[1] == '2' ? 2 : 1);   // W3 starts waiting first, W1 last
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace(name);
}

void XBOXAPI id_order_root(PVOID) {
    CHECK(NtCreateEvent(&g_event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    std::vector<HANDLE> h = {start(&late_waiter, const_cast<char*>("W1")), start(&late_waiter, const_cast<char*>("W2")),
                             start(&late_waiter, const_cast<char*>("W3"))};
    delay_ms(10);
    trace("root:set");
    NtSetEvent(g_event, nullptr);
    trace("root:after");
    wait_all(h);
    NtClose(g_event);
}

// ---- Scenario: self-suspend and resume (CRI's server thread does this, 0x0013B30D).
HANDLE g_suspender = nullptr;

void XBOXAPI self_suspender(PVOID) {
    trace("S:suspend");
    NtSuspendThread(g_suspender, nullptr);
    trace("S:resumed");
}

void XBOXAPI suspend_root(PVOID) {
    g_suspender = start(&self_suspender);
    delay_ms(1);
    trace("root:resume");
    NtResumeThread(g_suspender, nullptr);   // equal priority: S is ready but the root keeps the token
    trace("root:after");
    wait_all({g_suspender});
}

// ---- Scenario: a zero-length delay yields to an equal-priority ready thread (amendment A13).
void XBOXAPI yield_root(PVOID) {
    HANDLE a = start(&named, const_cast<char*>("A"));
    trace("root:before");
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, &zero);
    trace("root:after");
    wait_all({a});
}

// ---- Scenario: a timeout ends exactly at its virtual deadline.
void XBOXAPI timeout_root(PVOID) {
    HANDLE never = nullptr;
    CHECK(NtCreateEvent(&never, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    LARGE_INTEGER five_ms = relative_ms(5);
    const NTSTATUS status = NtWaitForSingleObject(never, FALSE, &five_ms);
    trace("status " + std::to_string(status) + " at " + std::to_string(detail::state().clock->now_ns()) + " ns");
    NtClose(never);
}

// ---- Scenario: a timer and its DPC expire when the clock moves, on the thread that moves it, at DISPATCH_LEVEL.
uint32_t g_dpc_thread = 0;
KIRQL g_dpc_irql = 0;

void XBOXAPI note_dpc(KDPC*, PVOID, PVOID, PVOID) {
    g_dpc_thread = detail::current_thread().unique_id;
    g_dpc_irql = detail::current_thread().kpcr[kpcr_off::Irql];
}

void XBOXAPI timer_root(PVOID) {
    KTIMER timer;
    KDPC dpc;
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeInitializeDpc(&dpc, &note_dpc, nullptr);
    KeSetTimer(&timer, relative_ms(4), &dpc);
    const NTSTATUS status = KeWaitForSingleObject(&timer, 0, kKernelMode, FALSE, nullptr);
    trace("timer " + std::to_string(status) + " at " + std::to_string(virtual_ms()) + " ms, DPC on thread " +
          std::to_string(g_dpc_thread) + " at IRQL " + std::to_string(g_dpc_irql) + ", root is thread " +
          std::to_string(detail::current_thread().unique_id));
}

// ---- Scenario: I/O completes inside the call and its APC goes to the issuing thread (spec M4b-D7).
int g_apc_runs = 0;
uint32_t g_apc_thread = 0;

void XBOXAPI note_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_runs;
    g_apc_thread = detail::current_thread().unique_id;
}

void XBOXAPI io_root(PVOID) {
    XPath p("\\Device\\Harddisk0\\Partition1\\io.txt");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtCreateFile(&h, GENERIC_READ, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN, 0) == STATUS_SUCCESS);
    char buffer[4] = {};
    LARGE_INTEGER zero{0};
    const NTSTATUS read = NtReadFile(h, nullptr, &note_apc, nullptr, &iosb, buffer, 4, &zero);
    trace("read " + std::to_string(read) + ", iosb " + std::to_string(iosb.Status));   // never STATUS_PENDING (0x103)
    LARGE_INTEGER one_ms = relative_ms(1);
    const NTSTATUS wait = KeDelayExecutionThread(kUserMode, TRUE, &one_ms);   // alertable: the APC is delivered
    trace("wait " + std::to_string(wait) + ", APC ran " + std::to_string(g_apc_runs) + " time(s), on the issuer: " +
          std::to_string(g_apc_thread == detail::current_thread().unique_id));
    NtClose(h);
}

// ---- Scenario: an exiting thread's pool blocks are free before the next holder runs (pre-flight P1).
uintptr_t g_exited_context = 0;

void XBOXAPI note_context(PVOID) {
    g_exited_context = uintptr_t(&detail::current_thread());   // its ThreadContext is a low-pool block
}

void XBOXAPI pool_reuse_root(PVOID) {
    HANDLE a = start(&note_context);
    NtWaitForSingleObject(a, FALSE, nullptr);   // A runs and exits; its exit readies the root, the next holder
    // First fit: a fresh kernel has no earlier free block this large, so the lowest one that fits is the context A's
    // exit freed, provided the frees came before the root ran. The handle keeps A's thread object (not its context).
    void* block = ExAllocatePool(ULONG(sizeof(detail::ThreadContext)));
    trace(uintptr_t(block) == g_exited_context ? "reused" : "not reused");
    ExFreePool(block);
    NtClose(a);
}

// ---- Scenario: a zero-length delay at DISPATCH_LEVEL is a poll, not a yield (pre-flight P5).
void XBOXAPI dispatch_poll_root(PVOID) {
    HANDLE a = start(&named, const_cast<char*>("A"));
    const KIRQL old_irql = KeRaiseIrqlToDpcLevel();
    LARGE_INTEGER zero{0};
    KeDelayExecutionThread(kKernelMode, FALSE, &zero);
    trace("root:at-dispatch");
    KfLowerIrql(old_irql);
    wait_all({a});
}

// ---- Scenario: a Sleep(0) poll sees a DPC that became due while it polled (pre-flight P5).
volatile bool g_polled_dpc_ran = false;

void XBOXAPI set_polled_flag(KDPC*, PVOID, PVOID, PVOID) {
    g_polled_dpc_ran = true;
}

void XBOXAPI dpc_poll_root(PVOID) {
    g_polled_dpc_ran = false;
    KTIMER timer;
    KDPC dpc;
    KeInitializeTimerEx(&timer, NotificationTimer);
    KeInitializeDpc(&dpc, &set_polled_flag, nullptr);
    LARGE_INTEGER one_tick{-1};   // 100 ns from now
    KeSetTimer(&timer, one_tick, &dpc);
    int polls = 0;
    while (!g_polled_dpc_ran && polls < 10) {
        KeQueryInterruptTime();   // a guest read: the clock steps 1 us, past the due time
        LARGE_INTEGER zero{0};
        KeDelayExecutionThread(kKernelMode, FALSE, &zero);
        ++polls;
    }
    trace("DPC after " + std::to_string(polls) + " poll(s)");
    KeCancelTimer(&timer);
}

// ---- Scenario: a deadlock is reported, and an outside signal (the test's main thread) ends it.
std::atomic<int> g_failures{0};
std::string g_failure;

void record_failure(const char* message) {
    std::lock_guard<std::mutex> guard(g_trace_lock);
    g_failure = message;
    ++g_failures;
}

void XBOXAPI forever_waiter(PVOID) {
    NtWaitForSingleObject(g_event, FALSE, nullptr);
    trace("X:released");
}

void XBOXAPI deadlock_root(PVOID) {
    wait_all({start(&forever_waiter)});   // X waits on an event no guest thread sets; the root waits on X
    trace("root:done");
}

}  // namespace

TEST_CASE("delays end in virtual-time order and equal deadlines wake in id order, the same on 50 runs (spec M4b-D5)") {
    // By hand: everyone traces at 0 in creation order, then the clock jumps from deadline to deadline: B at 2, A at
    // 3, B at 4, C at 5, A at 6 (B's last delay also ends at 6: B is readied after A and ends without tracing), C at 10.
    const std::vector<std::string> expected = {"A@0", "B@0", "C@0", "B@2", "A@3", "B@4", "C@5", "A@6", "C@10"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&sleepers_root) == expected);
    }
}

TEST_CASE("the next holder is the ready thread with the highest priority, whatever order they became ready in") {
    const std::vector<std::string> expected = {"H", "M", "L"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&priorities_root) == expected);
    }
}

TEST_CASE("readying a higher-priority thread hands it the token at once (amendment A6)") {
    const std::vector<std::string> expected = {"root:set", "W:woke", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&preemption_root) == expected);
    }
}

TEST_CASE("one signal readies its waiters in kernel-thread-id order, and an equal priority does not preempt") {
    const std::vector<std::string> expected = {"root:set", "root:after", "W1", "W2", "W3"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&id_order_root) == expected);
    }
}

TEST_CASE("a thread that suspends itself gives up the token until NtResumeThread readies it") {
    const std::vector<std::string> expected = {"S:suspend", "root:resume", "root:after", "S:resumed"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&suspend_root) == expected);
    }
}

TEST_CASE("a zero-length delay yields to an equal-priority ready thread (amendment A13)") {
    const std::vector<std::string> expected = {"root:before", "A", "root:after"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&yield_root) == expected);
    }
}

TEST_CASE("an exiting thread frees its pool blocks before the next holder runs (pre-flight P1)") {
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&pool_reuse_root) == std::vector<std::string>{"reused"});
    }
}

TEST_CASE("a zero-length delay at DISPATCH_LEVEL does not yield (pre-flight P5)") {
    // Without the IRQL rule A would run inside the delay, while the root holds the dispatch lock.
    const std::vector<std::string> expected = {"root:at-dispatch", "A"};
    for (int run = 0; run < 50; ++run) {
        INFO("run ", run);
        REQUIRE(run_scenario(&dispatch_poll_root) == expected);
    }
}

TEST_CASE("a Sleep(0) poll runs the timers that are due before it yields (pre-flight P5)") {
    CHECK(run_scenario(&dpc_poll_root) == std::vector<std::string>{"DPC after 1 poll(s)"});
}

TEST_CASE("a wait times out exactly at its virtual deadline, with no host wait") {
    const uint64_t start = xplat_monotonic_ns();
    // STATUS_TIMEOUT is 0x102 = 258. Nothing read the clock through a guest read, so it is exactly 5 ms.
    CHECK(run_scenario(&timeout_root) == std::vector<std::string>{"status 258 at 5000000 ns"});
    CHECK(xplat_monotonic_ns() - start < 2'000'000'000ull);   // virtual milliseconds, not host ones (generous bound)
}

TEST_CASE("an expired timer's DPC runs on the thread that moves the clock, at DISPATCH_LEVEL (spec M4b-D5)") {
    // The root is the only guest thread, so it moves the clock to the timer's due time and runs the DPC itself.
    const std::vector<std::string> trace_lines = run_scenario(&timer_root);
    REQUIRE(trace_lines.size() == 1);
    // STATUS_WAIT_0 = 0; DISPATCH_LEVEL = 2; the root is the first guest thread of the kernel, id 4.
    CHECK(trace_lines[0] == "timer 0 at 4 ms, DPC on thread 4 at IRQL 2, root is thread 4");
}

TEST_CASE("I/O completes inside the call and its APC is delivered to the issuing thread (spec M4b-D7)") {
    g_apc_runs = 0;
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
    }
    // Its own fixture rather than run_scenario's: the file must be in the fixture's userdata before the thread opens it.
    KernelFixture f({}, /*deterministic=*/true);
    write_host_file(f.root / "userdata" / "hdd" / "io.txt", "data");
    HANDLE h = start(&io_root);
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    REQUIRE(NtWaitForSingleObject(h, FALSE, &ten_seconds) == STATUS_WAIT_0);
    NtClose(h);
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        lines = g_trace;
    }
    // STATUS_SUCCESS = 0; STATUS_USER_APC = 0xC0 = 192.
    CHECK(lines == std::vector<std::string>{"read 0, iosb 0", "wait 192, APC ran 1 time(s), on the issuer: 1"});
}

TEST_CASE("a deadlock is reported with every thread's state, and an outside signal ends it (amendment A11)") {
    g_failures = 0;
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        g_trace.clear();
        g_failure.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log, &record_failure}, /*deterministic=*/true);
    REQUIRE(NtCreateEvent(&g_event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    // Pre-flight P16: whatever fails below, the event is set before ~Kernel waits for the parked guest threads, so a
    // failure fails the test instead of hanging the binary. Only CHECKs come before the release.
    struct ReleaseOnExit {
        ~ReleaseOnExit() {
            if (g_event) NtSetEvent(g_event, nullptr);
        }
    } release_on_exit;
    HANDLE root = start(&deadlock_root);
    for (int i = 0; i < 500 && g_failures == 0; ++i) xplat_sleep_ns(10'000'000);   // up to 5 s of host time
    CHECK(g_failures == 1);
    {
        std::lock_guard<std::mutex> guard(g_trace_lock);
        CHECK(g_failure.rfind("lockstep: deadlock", 0) == 0);
        CHECK(g_failure.find("thread 4 blocked (no deadline)") != std::string::npos);   // the root
        CHECK(g_failure.find("thread 8 blocked (no deadline)") != std::string::npos);   // X
    }
    const std::optional<LockstepProgress> idle = f.kernel->lockstep_progress();
    CHECK(idle.has_value());
    if (idle) CHECK_FALSE(idle->has_holder);
    NtSetEvent(g_event, nullptr);   // the main thread is outside the token; X takes the idle token
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    CHECK(NtWaitForSingleObject(root, FALSE, &ten_seconds) == STATUS_WAIT_0);
    NtClose(root);
    NtClose(g_event);
    g_event = nullptr;
    std::lock_guard<std::mutex> guard(g_trace_lock);
    CHECK(g_trace == std::vector<std::string>{"X:released", "root:done"});
}

TEST_CASE("only the token holder's clock reads step the clock; progress counts hand-offs (amendments A5, A2)") {
    KernelFixture f({}, /*deterministic=*/true);
    HANDLE h = start(&named, const_cast<char*>("only"));
    LARGE_INTEGER ten_seconds = relative_ms(10'000);
    REQUIRE(NtWaitForSingleObject(h, FALSE, &ten_seconds) == STATUS_WAIT_0);
    NtClose(h);
    // Every guest thread has ended: the main thread reads, and the clock does not move.
    const uint64_t a = KeQueryInterruptTime();
    const uint64_t b = KeQueryInterruptTime();
    CHECK(a == b);
    const std::optional<LockstepProgress> p = f.kernel->lockstep_progress();
    REQUIRE(p.has_value());
    CHECK(p->progress >= 1);   // at least the hand-off to the thread
    CHECK_FALSE(p->has_holder);
}

TEST_CASE("in normal mode there is no run token") {
    KernelFixture f;
    CHECK(detail::state().token == nullptr);
    CHECK_FALSE(f.kernel->lockstep_progress().has_value());
}
```

Add `xkrnl/test_run_token.cpp` to the kernel tests in `tests/CMakeLists.txt`.

- [ ] **Step 2: Run the build to see it fail**

`build.ps1 -Preset win-x86-debug -NoTest`. Expected: compile errors (`HostHooks` has no third member, `LockstepProgress`, `lockstep_progress`, `KernelState::token` do not exist).

- [ ] **Step 3: The token**

Create `libs/xkrnl/src/run_token.h`:

```cpp
#pragma once
// The run token (spec M4b-D5, §4.2). In deterministic mode exactly one guest thread runs guest code at a time, like the
// Xbox's one CPU: the one that holds the token. The token changes hands only inside the kernel:
//   - when the holder blocks (a dispatcher wait or delay that is not yet satisfied), suspends itself, or exits;
//   - at a zero-length delay below DISPATCH_LEVEL, to a ready thread of equal or higher priority (amendment A13);
//   - at a preemption point (the end of KeSetEvent, NtSetEvent, NtResumeThread, RtlLeaveCriticalSection,
//     PsCreateSystemThreadEx), to a ready thread of strictly higher priority (amendment A6).
// The next holder is the ready thread with the highest Xbox priority (ThreadContext::base_priority, plan ruling R4),
// then the earliest to become ready, then the lowest kernel thread id. When nothing is ready, the thread giving up the
// token runs the expired timers and queued DPCs at DISPATCH_LEVEL, moves the virtual clock to the earliest deadline (a
// wait's or a timer's), and readies the waits that timed out. A woken waiter re-checks its wait once it holds the
// token. Participants are the guest threads the kernel starts; adopted host threads stay outside (plan ruling R3).
//
// An exiting thread hands on in two halves (pre-flight P1): exit_choose_locked() runs what is due and finds a ready
// thread while nobody holds the token; finish_guest_thread() then frees the thread's pool blocks; exit_hand_on_locked()
// hands the token on. So the next holder's first pool allocations land in the same place on every run.
//
// Locking: every token state is guarded by the dispatcher lock (ke_dispatcher.h). The _locked functions are called
// with it held; they let go of it while the thread sleeps, runs timers and DPCs (lock order: dispatch lock, timer-queue
// lock, dispatcher lock), paces, or reports a deadlock. preempt_point() takes it itself.
#include <atomic>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "xkrnl/xbox_types.h"

namespace xkrnl::detail {

struct KernelState;
struct ThreadContext;

// Spec §4.2 "States per guest thread"; Outside is a thread that does not take part (plan ruling R3).
enum class TokenState : uint8_t { Outside, Ready, Running, Blocked, Suspended, Exited };
const char* describe(TokenState state);

// What a Blocked thread waits for, so signals know whom to ready.
struct BlockedWait {
    DISPATCHER_HEADER* const* objects = nullptr;
    uint32_t count = 0;
    bool wakes_on_user_apc = false;        // an alertable user-mode wait: a queued user APC readies it
    std::optional<uint64_t> deadline_ns;   // virtual time at which it times out; nullopt: never
};

// A thread's token bookkeeping (a member of ThreadContext), guarded by the dispatcher lock.
struct TokenSlot {
    TokenState state = TokenState::Outside;
    int64_t ready_order = 0;       // lower runs first among equal priorities; a preempted holder gets a negative one
    BlockedWait wait;
    uint64_t host_thread_id = 0;   // xplat_thread_current_id() of its host thread, for the watchdog's EIP sample
};

// What the watchdog reads without a lock (amendment A2).
struct TokenProgress {
    uint64_t progress = 0;   // grows at every blocking or exit hand-off to another thread and every clock move
    bool has_holder = false;
    bool pacing = false;     // the holder sleeps until host time catches up (paced mode): not stuck
    uint32_t holder_id = 0;
    uint64_t holder_host_thread = 0;
};

class RunToken {
public:
    RunToken(KernelState& k, bool paced);
    RunToken(const RunToken&) = delete;
    RunToken& operator=(const RunToken&) = delete;

    bool participates(const ThreadContext& t) const;
    // No lock needed: only the holder hands the token on, so a thread that sees itself as holder stays holder.
    bool is_holder(const ThreadContext* t) const;
    TokenProgress progress() const;

    // ---- With the dispatcher lock held ----
    void add_locked(ThreadContext& t, bool suspended);   // a new guest thread joins (Ready or Suspended)
    void forget_locked(ThreadContext& t);                // its host thread could not be started
    void wait_for_turn_locked(ThreadContext& self);      // a thread's start (the start gate): sleeps until it holds the token
    void block_locked(ThreadContext& self, const BlockedWait& wait);
    void yield_locked(ThreadContext& self);              // a zero-length delay below DISPATCH_LEVEL (amendment A13)
    void suspend_self_locked(ThreadContext& self);
    // The two halves of a thread's exit (pre-flight P1); finish_guest_thread frees the thread's context in between.
    void exit_choose_locked(ThreadContext& self);   // leaves the token unheld; runs what is due until a thread is ready
    void exit_hand_on_locked();                     // hands the token to the best ready thread, or goes idle
    void signaled_locked(const DISPATCHER_HEADER& header);
    void apc_queued_locked(ThreadContext& t);
    void resumed_locked(ThreadContext& t);               // its suspend count reached 0
    void suspended_before_start_locked(ThreadContext& t);
    std::string describe_threads_locked() const;

    // ---- With no kernel lock held ----
    void preempt_point(ThreadContext* caller);

private:
    void schedule_locked(ThreadContext& self);
    ThreadContext* wait_for_ready_locked(ThreadContext& self);
    ThreadContext* best_ready_locked() const;
    // hand_idle = false: the caller readies several threads and hands an idle token to the best of them afterwards.
    void make_ready_locked(ThreadContext& t, bool at_front, bool hand_idle = true);
    void hand_idle_token_locked();
    // counts_as_progress: blocking and exit hand-offs do; yields and preemptions do not (pre-flight P5).
    void hand_to_locked(ThreadContext& next, bool counts_as_progress);
    void park_until_holder_locked(ThreadContext& self);
    std::optional<uint64_t> earliest_wait_deadline_locked() const;
    void ready_timed_out_locked(uint64_t now_ns);
    void go_idle_locked();
    void pace_until(uint64_t virtual_ns);

    KernelState& k_;
    const bool paced_;
    std::vector<ThreadContext*> threads_;   // participants that have not exited, in kernel-thread-id order
    std::atomic<ThreadContext*> holder_{nullptr};
    std::atomic<uint32_t> holder_id_{0};
    std::atomic<uint64_t> holder_host_thread_{0};
    std::atomic<uint64_t> progress_{0};
    std::atomic<bool> pacing_{false};
    bool handing_over_ = false;   // an exiting thread is between exit_choose_locked and exit_hand_on_locked
    int64_t next_back_ = 1;
    int64_t next_front_ = 0;
    std::optional<uint64_t> pacing_origin_ns_;   // host time of virtual time 0 (amendment A12)
};

}  // namespace xkrnl::detail
```

Create `libs/xkrnl/src/run_token.cpp`:

```cpp
// The run token (spec M4b-D5, §4.2). run_token.h has the rules; wait_for_ready_locked() is the scheduling loop.
#include "run_token.h"

#include <xplat/xplat.h>

#include <algorithm>

#include "kernel_state.h"
#include "time_util.h"
#include "xkrnl/kpcr.h"

namespace xkrnl::detail {
namespace {

bool waits_on(const BlockedWait& wait, const DISPATCHER_HEADER& header) {
    for (uint32_t i = 0; i < wait.count; ++i) {
        if (wait.objects[i] == &header) return true;
    }
    return false;
}

}  // namespace

const char* describe(TokenState state) {
    switch (state) {
        case TokenState::Outside: return "outside";
        case TokenState::Ready: return "ready";
        case TokenState::Running: return "running";
        case TokenState::Blocked: return "blocked";
        case TokenState::Suspended: return "suspended";
        case TokenState::Exited: return "exited";
    }
    return "unknown";
}

RunToken::RunToken(KernelState& k, bool paced) : k_(k), paced_(paced) {}

bool RunToken::participates(const ThreadContext& t) const {
    return t.token.state != TokenState::Outside;
}

bool RunToken::is_holder(const ThreadContext* t) const {
    return t != nullptr && holder_.load() == t;
}

TokenProgress RunToken::progress() const {
    TokenProgress p;
    p.progress = progress_.load();
    p.has_holder = holder_.load() != nullptr;
    p.pacing = pacing_.load();
    p.holder_id = holder_id_.load();
    p.holder_host_thread = holder_host_thread_.load();
    return p;
}

void RunToken::add_locked(ThreadContext& t, bool suspended) {
    const auto by_id = [](const ThreadContext* a, const ThreadContext* b) { return a->unique_id < b->unique_id; };
    threads_.insert(std::lower_bound(threads_.begin(), threads_.end(), &t, by_id), &t);
    if (suspended) {
        t.token.state = TokenState::Suspended;
    } else {
        make_ready_locked(t, /*at_front=*/false);
    }
}

void RunToken::forget_locked(ThreadContext& t) {
    threads_.erase(std::remove(threads_.begin(), threads_.end(), &t), threads_.end());
    t.token.state = TokenState::Outside;
    if (holder_.load() == &t) {
        holder_ = nullptr;   // it was handed the idle token at add_locked: pass it on
        hand_idle_token_locked();
    }
}

void RunToken::make_ready_locked(ThreadContext& t, bool at_front, bool hand_idle) {
    t.token.state = TokenState::Ready;
    t.token.ready_order = at_front ? next_front_-- : next_back_++;
    if (hand_idle) hand_idle_token_locked();
}

// An idle token (no holder: the first thread, or after an idle stop, amendment A11) goes to the best ready thread at
// once (pre-flight P19), unless an exiting thread is between its two halves (pre-flight P1).
void RunToken::hand_idle_token_locked() {
    if (holder_.load() != nullptr || handing_over_) return;
    if (ThreadContext* best = best_ready_locked()) hand_to_locked(*best, /*counts_as_progress=*/true);
}

ThreadContext* RunToken::best_ready_locked() const {
    ThreadContext* best = nullptr;
    // threads_ is in kernel-thread-id order, so of two candidates equal in priority and order the lower id stays.
    for (ThreadContext* t : threads_) {
        if (t->token.state != TokenState::Ready) continue;
        const bool better = !best || t->base_priority > best->base_priority ||
                            (t->base_priority == best->base_priority && t->token.ready_order < best->token.ready_order);
        if (better) best = t;
    }
    return best;
}

void RunToken::hand_to_locked(ThreadContext& next, bool counts_as_progress) {
    next.token.state = TokenState::Running;
    if (holder_.load() != &next) {
        holder_ = &next;
        holder_id_ = next.unique_id;
        holder_host_thread_ = next.token.host_thread_id;
        // Pre-flight P5: two threads handing the token back and forth with Sleep(0) or preemption are not progress,
        // so the watchdog still sees such a livelock.
        if (counts_as_progress) ++progress_;
    }
    xplat_cond_signal(next.wake);
}

void RunToken::park_until_holder_locked(ThreadContext& self) {
    // Wake-ups can be spurious (NtResumeThread's own signal, for one), so loop on the holder.
    while (holder_.load() != &self) k_.dispatcher.park_locked(self);
}

void RunToken::wait_for_turn_locked(ThreadContext& self) {
    self.token.host_thread_id = xplat_thread_current_id();
    park_until_holder_locked(self);
    holder_host_thread_ = self.token.host_thread_id;   // a thread may be handed the token before its host thread runs
    if (!pacing_origin_ns_) pacing_origin_ns_ = xplat_monotonic_ns() - k_.clock->now_ns();   // amendment A12
}

void RunToken::block_locked(ThreadContext& self, const BlockedWait& wait) {
    self.token.wait = wait;
    self.token.state = TokenState::Blocked;
    schedule_locked(self);
    self.token.wait = BlockedWait{};
}

void RunToken::yield_locked(ThreadContext& self) {
    ThreadContext* best = best_ready_locked();
    if (!best || best->base_priority < self.base_priority) return;   // nobody of equal or higher priority is waiting
    make_ready_locked(self, /*at_front=*/false, /*hand_idle=*/false);
    hand_to_locked(*best, /*counts_as_progress=*/false);
    park_until_holder_locked(self);
}

void RunToken::suspend_self_locked(ThreadContext& self) {
    self.token.state = TokenState::Suspended;
    schedule_locked(self);
}

void RunToken::exit_choose_locked(ThreadContext& self) {
    self.token.state = TokenState::Exited;
    threads_.erase(std::remove(threads_.begin(), threads_.end(), &self), threads_.end());
    // Pre-flight P1: nobody may run before this thread's pool blocks are freed (finish_guest_thread destroys its
    // context between this call and exit_hand_on_locked). The token stays unheld meanwhile, and handing_over_ keeps
    // a readied thread from taking it as an idle token.
    holder_ = nullptr;
    holder_id_ = 0;
    holder_host_thread_ = 0;
    handing_over_ = true;
    // Due timers and DPCs still run on this thread (it is bound and has its context), and the clock moves until a
    // thread is ready or nothing is scheduled. exit_hand_on_locked chooses again: the frees ready nobody.
    wait_for_ready_locked(self);
}

void RunToken::exit_hand_on_locked() {
    handing_over_ = false;
    if (ThreadContext* next = best_ready_locked()) {
        hand_to_locked(*next, /*counts_as_progress=*/true);
    } else {
        go_idle_locked();
    }
}

void RunToken::signaled_locked(const DISPATCHER_HEADER& header) {
    for (ThreadContext* t : threads_) {   // kernel-thread-id order (spec §4.2)
        if (t->token.state == TokenState::Blocked && waits_on(t->token.wait, header))
            make_ready_locked(*t, /*at_front=*/false, /*hand_idle=*/false);
    }
    hand_idle_token_locked();   // pre-flight P19: an idle token goes to the best of them, not to the first
}

void RunToken::apc_queued_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Blocked && t.token.wait.wakes_on_user_apc) make_ready_locked(t, false);
}

void RunToken::resumed_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Suspended) make_ready_locked(t, false);
}

void RunToken::suspended_before_start_locked(ThreadContext& t) {
    if (t.token.state == TokenState::Ready) t.token.state = TokenState::Suspended;
}

std::optional<uint64_t> RunToken::earliest_wait_deadline_locked() const {
    std::optional<uint64_t> earliest;
    for (const ThreadContext* t : threads_) {
        const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
        if (t->token.state == TokenState::Blocked && deadline && (!earliest || *deadline < *earliest)) earliest = deadline;
    }
    return earliest;
}

void RunToken::ready_timed_out_locked(uint64_t now_ns) {
    for (ThreadContext* t : threads_) {   // kernel-thread-id order
        const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
        if (t->token.state == TokenState::Blocked && deadline && *deadline <= now_ns)
            make_ready_locked(*t, /*at_front=*/false, /*hand_idle=*/false);
    }
    hand_idle_token_locked();
}

// Until some thread is ready: run what is due (expired timers and queued DPCs, on `self` at DISPATCH_LEVEL, spec
// M4b-D5), and if still nothing is ready, move the clock to the earliest deadline (spec M4b-D4 (a)). Returns the ready
// thread to hand the token to, or nullptr when nothing is ready or scheduled. Called and returns with the dispatcher
// lock held; lets go of it for service() (which takes the timer-queue lock and raises: AGENTS lock order) and pacing.
ThreadContext* RunToken::wait_for_ready_locked(ThreadContext& self) {
    for (;;) {
        k_.dispatcher.unlock();
        k_.timers.service(self, interrupt_time_100ns(k_));
        k_.dispatcher.lock();
        if (ThreadContext* next = best_ready_locked()) return next;
        std::optional<uint64_t> target = earliest_wait_deadline_locked();
        k_.dispatcher.unlock();
        // Pre-flight P7: a DPC may have queued another DPC; it runs before anything is decided.
        if (k_.timers.has_queued_dpcs()) {
            k_.dispatcher.lock();
            continue;
        }
        if (const std::optional<uint64_t> due = k_.timers.earliest_due_100ns()) {
            const uint64_t due_ns = *due > UINT64_MAX / 100 ? UINT64_MAX : *due * 100;
            if (!target || due_ns < *target) target = due_ns;
        }
        if (!target) {
            k_.dispatcher.lock();
            return nullptr;
        }
        pace_until(*target);
        k_.clock->advance_to(*target);
        ++progress_;
        k_.dispatcher.lock();
        ready_timed_out_locked(k_.clock->now_ns());
    }
}

// The holder `self` stops running (it blocked or suspended itself): hand the token on, then sleep until it comes back.
void RunToken::schedule_locked(ThreadContext& self) {
    if (ThreadContext* next = wait_for_ready_locked(self)) {
        hand_to_locked(*next, /*counts_as_progress=*/true);
    } else {
        go_idle_locked();
    }
    park_until_holder_locked(self);
}

void RunToken::go_idle_locked() {
    holder_ = nullptr;
    holder_id_ = 0;
    holder_host_thread_ = 0;
    if (threads_.empty()) return;   // every guest thread has exited: nothing is stuck
    // Amendment A11: nothing can run, nothing is scheduled, and guest threads remain.
    const std::string message =
        "lockstep: deadlock (no guest thread can run and nothing is scheduled): " + describe_threads_locked();
    // Pre-flight P6: the log line and the host's hook (ExitProcess in jsrf.exe: exit code 4) run without the lock.
    k_.dispatcher.unlock();
    log(LogLevel::Error, "%s", message.c_str());
    if (k_.hooks.lockstep_failed) k_.hooks.lockstep_failed(message.c_str());
    k_.dispatcher.lock();
}

std::string RunToken::describe_threads_locked() const {
    std::string text;
    for (const ThreadContext* t : threads_) {
        if (!text.empty()) text += ", ";
        text += "thread " + std::to_string(t->unique_id) + " " + describe(t->token.state);
        if (t->token.state == TokenState::Blocked) {
            const std::optional<uint64_t>& deadline = t->token.wait.deadline_ns;
            text += deadline ? " (until " + std::to_string(*deadline / 1000) + " us)" : " (no deadline)";
        }
    }
    return text;
}

void RunToken::pace_until(uint64_t virtual_ns) {
    if (!paced_ || !pacing_origin_ns_) return;
    const uint64_t due = *pacing_origin_ns_ + virtual_ns;
    const uint64_t now = xplat_monotonic_ns();
    if (now >= due) return;   // behind host time: run as fast as possible until it catches up
    pacing_ = true;
    xplat_sleep_ns(due - now);
    pacing_ = false;
}

void RunToken::preempt_point(ThreadContext* caller) {
    // Amendment A6: only the running holder below DISPATCH_LEVEL yields (NT defers dispatching while IRQL is raised).
    if (!is_holder(caller) || caller->kpcr[kpcr_off::Irql] >= DISPATCH_LEVEL) return;
    k_.dispatcher.lock();
    ThreadContext* best = best_ready_locked();
    if (caller->token.state == TokenState::Running && best && best->base_priority > caller->base_priority) {
        // NT's KiReadyThread: a preempted thread goes to the front of its priority's queue.
        make_ready_locked(*caller, /*at_front=*/true, /*hand_idle=*/false);
        hand_to_locked(*best, /*counts_as_progress=*/false);
        park_until_holder_locked(*caller);
    }
    k_.dispatcher.unlock();
}

}  // namespace xkrnl::detail
```

`thread_context.h`: include `"run_token.h"` and add to `ThreadContext`, after `disable_boost`:

```cpp
    // Deterministic mode (spec M4b-D5): this thread's place with the run token. Guarded by the dispatcher lock.
    TokenSlot token;
```

- [ ] **Step 4: The kernel's state and public API**

`kernel.h`: in `HostHooks`, add last:

```cpp
    // Deterministic mode: no guest thread can run and nothing is scheduled (spec M4b-D5, amendment A11). `message` is
    // the logged `lockstep: deadlock ...` line. jsrf.exe ends the process with exit code 4. Null (tests): the run
    // token goes idle, and the next thread that becomes ready takes it.
    void (*lockstep_failed)(const char* message) = nullptr;
```

Before `class Kernel`:

```cpp
// The run token's progress, for the host's watchdog (spec M4b-D10, amendment A2).
struct LockstepProgress {
    uint64_t progress = 0;   // grows at every hand-off and every clock move
    bool has_holder = false;
    bool pacing = false;
    uint32_t holder_id = 0;
    uint64_t holder_host_thread = 0;   // xplat_thread_current_id() of the holder
};
```

and in `class Kernel`: `std::optional<LockstepProgress> lockstep_progress() const;   // nullopt in normal mode`.

`kernel_state.h`: include `"run_token.h"`; add after `clock` (last):

```cpp
    // Deterministic mode only (spec M4b-D5); null in normal mode. The dispatcher holds a pointer to it.
    std::unique_ptr<RunToken> token;
```

`kernel.cpp`: the constructor's deterministic block becomes

```cpp
    if (config.deterministic) {
        clock = std::make_unique<VirtualClock>(static_cast<volatile uint32_t*>(data.get(data_ordinal::KeTickCount)));
        token = std::make_unique<RunToken>(*this, config.paced);
        dispatcher.attach_token(token.get());
    }
```

and add:

```cpp
std::optional<LockstepProgress> Kernel::lockstep_progress() const {
    if (!state_->token) return std::nullopt;
    const detail::TokenProgress p = state_->token->progress();
    return LockstepProgress{p.progress, p.has_holder, p.pacing, p.holder_id, p.holder_host_thread};
}
```

The entry thread joins the token (`start_entry_thread`, after `t->started = true;`):

```cpp
    if (k.token) {
        // Spec M4b-D5: the entry thread joins before its host thread exists. The token is idle, so it holds it at once.
        k.dispatcher.lock();
        k.token->add_locked(*t, /*suspended=*/false);
        k.dispatcher.unlock();
    }
```

and in its failure branch, before `k.threads.destroy(t)`: `if (k.token) { k.dispatcher.lock(); k.token->forget_locked(*t); k.dispatcher.unlock(); }`. In `entry_thread_main`, right after `bind_current_thread(*t);`:

```cpp
    if (KernelState& k = *t->owner; k.token) {   // spec M4b-D5: run only while holding the token
        k.dispatcher.lock();
        k.token->wait_for_turn_locked(*t);
        k.dispatcher.unlock();
    }
```

`ke_time.cpp`, `read_virtual_ns` (amendment A5):

```cpp
uint64_t read_virtual_ns(KernelState& k) {
    // Amendment A5: only the token holder's reads move the clock. Any other host thread (the render loop samples the
    // game's QPC for its pacing line) reads it as it is, so host scheduling cannot leak into virtual time.
    if (k.token && !k.token->is_holder(current_thread_or_null())) return k.clock->now_ns();
    return k.clock->read_ns();
}
```

`KeStallExecutionProcessor`'s deterministic branch (pre-flight P17, amendment A5): only the holder moves the clock.

```cpp
    if (k.clock) {
        // Spec M4b-D4: a stall moves virtual time on by its length instead of busy-waiting on the host clock. Only the
        // token holder's stall does (pre-flight P17): another host thread must not move the clock.
        if (!k.token || k.token->is_holder(detail::current_thread_or_null()))
            k.clock->advance_by(uint64_t(MicroSeconds) * 1000);
        return;
    }
```

- [ ] **Step 5: The dispatcher**

`ke_dispatcher.h`: forward-declare `class RunToken;`; add to `class Dispatcher`'s public part:

```cpp
    // Deterministic mode (spec M4b-D5): the run token every blocking point hands on. Set once, before any guest thread.
    void attach_token(RunToken* token) { token_ = token; }
    // With the lock held: sleeps on self.wake until signaled, the lock let go meanwhile. Unlike sleep_locked the thread
    // is not entered in the waiters list: only the run token wakes it (RunToken::park_until_holder_locked loops).
    void park_locked(ThreadContext& self);
```

private:

```cpp
    NTSTATUS wait_with_token(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type,
                             bool alertable, KPROCESSOR_MODE wait_mode, const LARGE_INTEGER* timeout);
    RunToken* token_ = nullptr;
```

and, outside the class: `NTSTATUS set_event_by_handle(KernelState& k, HANDLE event, LONG* previous_state);   // NtSetEvent without its preemption point (plan ruling R13)`.

`ke_dispatcher.cpp`, in the anonymous namespace (ruling R12: the block moves verbatim out of `wait`):

```cpp
// The wait's objects are signaled: consume them and give the status (spec M2 §4.2); nullopt while they are not.
// WaitAny takes the first signaled object; WaitAll needs all of them at once. A plain delay (count 0) never is.
std::optional<NTSTATUS> satisfy_locked(DISPATCHER_HEADER* const* objects, uint32_t count, WAIT_TYPE type) {
    if (count > 0 && type == WaitAny) {
        for (uint32_t i = 0; i < count; ++i) {
            if (objects[i]->SignalState > 0) {
                consume(*objects[i]);
                return STATUS_WAIT_0 + NTSTATUS(i);
            }
        }
    } else if (count > 0) {
        const bool all = std::all_of(objects, objects + count, [](const DISPATCHER_HEADER* h) {
            return h->SignalState > 0;
        });
        if (all) {
            for (uint32_t i = 0; i < count; ++i) consume(*objects[i]);
            return STATUS_WAIT_0;
        }
    }
    return std::nullopt;
}

// A wait's deadline in virtual time (deterministic mode): like deadline_for, against the virtual clock and the
// deterministic system time for absolute timeouts.
std::optional<uint64_t> virtual_deadline_ns(const KernelState& k, const LARGE_INTEGER* timeout) {
    if (!timeout) return std::nullopt;
    const uint64_t now = k.clock->now_ns();
    const uint64_t ticks = ticks_from_now_100ns(k, timeout->QuadPart);
    if (ticks == 0) return now;
    if (ticks > (UINT64_MAX - now) / 100) return std::nullopt;   // as good as forever (XAPI's INFINITE sleep)
    return now + ticks * 100;
}
```

In `Dispatcher::wait`, after the IRQL check and before `const bool deliver_apcs`, add the guard; and replace the two `if (count > 0 ...)` blocks in its loop with the helper:

```cpp
    if (token_ && token_->participates(self))
        return wait_with_token(self, objects, count, type, alertable, wait_mode, timeout);
    ...
    lock();
    for (;;) {
        if (const std::optional<NTSTATUS> satisfied = satisfy_locked(objects, count, type)) {
            unlock();
            return *satisfied;
        }
        if (deliver_apcs && !self.apcs.empty()) {   // unchanged from here on
```

Add the deterministic path:

```cpp
// A guest thread of a deterministic run (spec M4b-D5, §4.2). The same checks as wait(), but its deadline is in
// virtual time, and instead of sleeping it hands the run token on (RunToken::block_locked), which may move the clock to
// the earliest deadline. It checks everything again once it holds the token.
NTSTATUS Dispatcher::wait_with_token(ThreadContext& self, DISPATCHER_HEADER* const* objects, uint32_t count,
                                     WAIT_TYPE type, bool alertable, KPROCESSOR_MODE wait_mode,
                                     const LARGE_INTEGER* timeout) {
    KernelState& k = state();
    const bool deliver_apcs = alertable && wait_mode == kUserMode;
    const std::optional<uint64_t> deadline = virtual_deadline_ns(k, timeout);
    // Pre-flight P5: at DISPATCH_LEVEL or above a zero-length delay is a poll (the thread holds the dispatch lock).
    const bool zero_delay = count == 0 && timeout && timeout->QuadPart == 0 && self.kpcr[kpcr_off::Irql] < DISPATCH_LEVEL;
    lock();
    for (;;) {
        if (const std::optional<NTSTATUS> satisfied = satisfy_locked(objects, count, type)) {
            unlock();
            return *satisfied;
        }
        if (deliver_apcs && !self.apcs.empty()) {
            std::vector<UserApc> apcs;
            apcs.swap(self.apcs);
            unlock();
            for (const UserApc& apc : apcs) apc.routine(apc.context, apc.iosb, 0);   // guest code: never under the lock
            return STATUS_USER_APC;
        }
        if (zero_delay) {
            // Amendment A13: NT's zero-length delay (XAPI's Sleep(0)) gives the CPU to a ready thread of equal or higher
            // priority. Without this, a guest loop that polls with Sleep(0) would keep the token. Due timers and DPCs
            // run first (pre-flight P5), so a poll that waits for a DPC's effect sees it.
            unlock();
            k.timers.service(self, interrupt_time_100ns(k));
            lock();
            token_->yield_locked(self);
            unlock();
            return STATUS_TIMEOUT;
        }
        if (deadline && k.clock->now_ns() >= *deadline) {
            unlock();
            return STATUS_TIMEOUT;
        }
        token_->block_locked(self, BlockedWait{objects, count, deliver_apcs, deadline});
    }
}

void Dispatcher::park_locked(ThreadContext& self) {
    t_holds_dispatcher_lock = false;   // released while asleep
    xplat_cond_wait(self.wake, lock_);
    t_holds_dispatcher_lock = true;
}
```

The signals ready token waiters (each with the lock held, after `wake_waiters()`):

```cpp
// set_event:
    if (token_) token_->signaled_locked(event.Header);   // spec M4b-D5: ready the guest threads that wait on it
// signal:
    if (token_) token_->signaled_locked(header);
// queue_user_apc, after xplat_cond_signal(thread.wake):
    if (token_) token_->apc_queued_locked(thread);
```

The exported functions (ruling R13, amendment A6):

```cpp
LONG XBOXAPI KeSetEvent(KEVENT* Event, LONG /*Increment*/, BOOLEAN /*Wait*/) {
    // (keep the comment about Increment and Wait)
    detail::KernelState& k = detail::state();
    const LONG previous = k.dispatcher.set_event(*Event);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return previous;
}

namespace detail {
NTSTATUS set_event_by_handle(KernelState& k, HANDLE EventHandle, LONG* PreviousState) {
    void* body = nullptr;
    const NTSTATUS status = k.ob.reference_by_handle(EventHandle, k.ob.event_type.guest, &body);
    if (!nt_success(status)) return status;
    const LONG previous = k.dispatcher.set_event(*static_cast<KEVENT*>(body));
    if (PreviousState) *PreviousState = previous;
    k.ob.dereference(body);
    return STATUS_SUCCESS;
}
}  // namespace detail

NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, LONG* PreviousState) {
    detail::KernelState& k = detail::state();
    const NTSTATUS status = detail::set_event_by_handle(k, EventHandle, PreviousState);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return status;
}
```

`io_file.cpp`, `complete_io`: `if (event) set_event_by_handle(k, event, nullptr);` with the comment "not NtSetEvent: this runs under the file object's lock, where the run token must not change hands (plan ruling R13)".

`rtl_critical_section.cpp`, `RtlLeaveCriticalSection`'s waiter branch:

```cpp
        detail::KernelState& k = detail::state();
        k.dispatcher.set_event(*reinterpret_cast<KEVENT*>(&CriticalSection->Synchronization));
        if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
```

- [ ] **Step 6: Threads**

`ps_thread.cpp`:

`pass_start_gate`:

```cpp
void pass_start_gate(ThreadContext& t) {
    KernelState& k = *t.owner;
    k.dispatcher.lock();
    if (k.token) {
        // Spec M4b-D5: a thread created suspended is not ready until NtResumeThread brings its count to 0, so waiting
        // for the token is its start gate too.
        k.token->wait_for_turn_locked(t);
    } else {
        while (t.suspend_count > 0) k.dispatcher.sleep_locked(t);
    }
    t.started = true;
    // (the priority lines stay)
```

`finish_guest_thread`, the critical section:

```cpp
    k.dispatcher.lock();
    auto* object = reinterpret_cast<DISPATCHER_HEADER*>(t.kthread);
    object->SignalState = 1;
    k.dispatcher.wake_waiters();
    if (k.token) k.token->signaled_locked(*object);   // spec M4b-D5: ready whoever waits for this thread
    k.threads.forget(&t);
    // Pre-flight P1 (spec M4b-D5): choose the next holder now (due timers and DPCs run on this thread, which is still
    // bound and has its context), but hand the token on only after this thread's pool blocks are freed below, so the
    // next holder's first pool allocations land in the same place on every run.
    const bool hands_on_token = k.token && k.token->participates(t);
    if (hands_on_token) k.token->exit_choose_locked(t);
    k.dispatcher.unlock();
    unbind_current_thread();
    k.threads.destroy(&t);
    if (hands_on_token) {
        k.dispatcher.lock();
        k.token->exit_hand_on_locked();
        k.dispatcher.unlock();
    }
    k.exit.guest_thread_exited();   // last: it may let boot() return and the process end
```

(The existing `unbind_current_thread(); k.threads.destroy(&t); k.exit.guest_thread_exited();` lines after the critical section are the ones shown here: do not repeat them. In normal mode `hands_on_token` is false and the order is today's.)

`PsCreateSystemThreadEx`, after the `ThreadId` line and before the `log` line:

```cpp
    if (k.token) {
        // Spec M4b-D5: the new thread joins the token before its host thread exists (Ready, or Suspended for
        // CreateSuspended), so the order in which threads are created decides who runs, not the host.
        k.dispatcher.lock();
        k.token->add_locked(*t, CreateSuspended != 0);
        k.dispatcher.unlock();
    }
```

in the `!host_thread` branch, before `k.threads.destroy(t)`: `if (k.token) { k.dispatcher.lock(); k.token->forget_locked(*t); k.dispatcher.unlock(); }`; and before the final `return STATUS_SUCCESS;`: `if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6`.

`NtResumeThread`: the lambda captures `&k` and readies the thread:

```cpp
    const ULONG previous = detail::with_thread(k, body, [&k](detail::ThreadContext* t) -> ULONG {
        if (!t) return 0;   // the thread has ended
        const ULONG count = t->suspend_count;
        if (count > 0 && --t->suspend_count == 0) {
            xplat_cond_signal(t->wake);   // open the start gate
            if (k.token) k.token->resumed_locked(*t);   // spec M4b-D5: ready again
        }
        return count;
    });
    if (PreviousSuspendCount) *PreviousSuspendCount = previous;
    k.ob.dereference(body);
    if (k.token) k.token->preempt_point(detail::current_thread_or_null());   // amendment A6
    return STATUS_SUCCESS;
```

`NtSuspendThread`: in the `t == &caller` branch replace the sleep loop with

```cpp
        if (k.token) {
            while (t->suspend_count > 0) k.token->suspend_self_locked(*t);   // spec M4b-D5: gives up the token
        } else {
            while (t->suspend_count > 0) k.dispatcher.sleep_locked(*t);
        }
```

and the last `else` branch becomes `previous = t->suspend_count++; if (k.token) k.token->suspended_before_start_locked(*t);`.

- [ ] **Step 7: Run the tests and see them pass**

`build.ps1 -Preset win-x86-debug -NoTest`, then `jsrf_tests.exe --test-case="*token*,*delays end*,*highest priority*,*preempt*,*id order*,*suspends itself*,*zero-length*,*virtual deadline*,*DPC runs on the thread*,*I/O completes*,*deadlock*,*holder's clock*,*virtual clock*,*exiting thread frees*,*at DISPATCH_LEVEL does not yield*,*Sleep(0) poll*"`. All pass. If an ordering test fails only sometimes, the token has a race: do not loosen the test; find the path where a participant ran without holding the token (`is_holder` false at a `trace`) or where the token changed hands without the dispatcher lock. Then the whole `jsrf_tests.exe`: every normal-mode test still passes.

- [ ] **Step 8: Both presets, the integration tests, the spec**

Both presets in full; on x86 with `-Xbe`, `integration` and `integration_input` pass (normal mode is unchanged: every token call is behind `token_`/`k.token`). In the M4b spec: M4b-D4 gains A5 (only the holder's reads step; internal reads never), M4b-D5 gains A6 (the preemption points and the front of the order), A11 (deadlock with and without the hook), A12 (pacing origin) and A13 (zero-length delay); §4.2's `block(deadline)` paragraph says the clock target includes armed timers and that due timers and queued DPCs run before every choice.

- [ ] **Step 9: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add libs/xkrnl/CMakeLists.txt libs/xkrnl/include/xkrnl/kernel.h libs/xkrnl/src/run_token.h libs/xkrnl/src/run_token.cpp libs/xkrnl/src/kernel_state.h libs/xkrnl/src/kernel.cpp libs/xkrnl/src/thread_context.h libs/xkrnl/src/ke_dispatcher.h libs/xkrnl/src/ke_dispatcher.cpp libs/xkrnl/src/ke_time.cpp libs/xkrnl/src/ps_thread.cpp libs/xkrnl/src/rtl_critical_section.cpp libs/xkrnl/src/io_file.cpp tests/xkrnl/test_run_token.cpp tests/CMakeLists.txt docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Run token (M4b-D5): in deterministic mode one guest thread runs at a time; the token passes at kernel blocking points and preemption points, and the clock moves to the earliest deadline when nothing can run" -m "Expired timers and DPCs run on the thread that moves the clock; a deadlock is logged and reported to the host. Tests prove the interleaving is identical over 50 runs. Normal mode unchanged. Spec amendments A5, A6, A11, A12, A13." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 6: Deterministic mode in the host — options, the CRI glue, the watchdog

Spec M4b-D3 (`--deterministic`, `--unpaced`), M4b-D6 (glue, amendment A1), M4b-D10 (watchdog, amendment A2), M4b-D2 (refusal without the fixed arena), §4.1 `host/lockstep/`, §1 criterion 5 (first look); survey §9; rulings R5, R6, R10, R11, R16.

**Files:**
- Create: `symbols/game_patches.csv`, `host/lockstep/cri_glue.h`, `host/lockstep/cri_glue.cpp`, `host/lockstep/game_patches.h`, `host/lockstep/game_patches.cpp`, `host/lockstep/watchdog.h`, `host/lockstep/watchdog.cpp`, `libs/xplat/src/win32/thread_sample.cpp`, `libs/xplat/src/posix/thread_sample.cpp`
- Create (tests): `tests/host/test_cri_glue.cpp`, `tests/host/test_game_patches.cpp`, `tests/host/test_lockstep_watchdog.cpp`
- Modify: `tools/validate_symbols.py`, `host/symbols/symbol_db.h`, `host/symbols/symbol_db.cpp`, `host/cli.h`, `host/cli.cpp`, `host/boot.cpp`, `host/render_loop.h`, `host/render_loop.cpp`, `host/CMakeLists.txt`, `libs/xplat/include/xplat/xplat.h`, `libs/xplat/CMakeLists.txt`
- Modify (tests): `tests/host/test_symbol_db.cpp`, `tests/host/test_log_cli.cpp`, `tests/host/test_render_loop.cpp`, `tests/xplat/test_xplat.cpp`, `tests/CMakeLists.txt`
- Modify: `README.md`, `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (A2 into M4b-D10)

**Interfaces:**
- Consumes: `Config::deterministic`/`paced`, `HostHooks::lockstep_failed`, `Kernel::lockstep_progress()`, `Kernel::virtual_time_ns()`, `xkrnl::virtual_clock_now_ns()` (Tasks 4–5); `GuestArenaReservation::fixed` (Task 3); survey §9.1/§9.2.
- Produces:
  - `xplat.h`: `int xplat_thread_sample_pc(uint64_t thread_id, uint64_t* pc);`
  - `symbols/game_patches.csv` (header `address,name,bytes,reason`); `host::symbols::GamePatchSym { uint32_t address; std::string name; std::vector<uint8_t> bytes; std::string reason; }`, `SymbolDb::game_patches()`.
  - `host/lockstep/cri_glue.h` (`host::lockstep`): the `kCri*`/`kVblankCounter` constants, `struct CriGlueServices`, `void set_cri_glue_services(const CriGlueServices&)`, `std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb&, std::string& err)`, `void XCDECL cri_lock()`, `void XCDECL cri_unlock()`, `void XCDECL cri_server_handshake()`, `uint32_t XCDECL vblank_counter_read()`, `struct GameReplacement { const char* name; const void* function; }`, `const std::vector<GameReplacement>& deterministic_game_replacements()`.
  - `host/lockstep/game_patches.h`: `bool apply_game_patches(const std::vector<symbols::GamePatchSym>& rows, const std::vector<GameReplacement>& replacements, loader::VaSpan mem, std::string& err, std::vector<patch::PatchRecord>* log = nullptr);`
  - `host/lockstep/watchdog.h`: `kWatchdogLimitNs` (10 s), `kWatchdogPollNs` (250 ms), `class WatchdogLogic { bool stuck(const xkrnl::LockstepProgress&, uint64_t now_ns); }`, `std::string format_stuck_line(uint32_t thread_id, uint32_t eip, const std::string& symbol)`, `void start_watchdog(xkrnl::Kernel&, const symbols::SymbolDb&)`.
  - `host::Options::deterministic`, `host::Options::unpaced`; `host::RenderLoopHooks::deadline_now_ns`.
  - Log lines: `lockstep: deterministic mode, paced` / `unpaced`; `lockstep: token held by thread <id> for 10 s at EIP 0x<eip> [<symbol>]`; exit code 4.

- [ ] **Step 1: The patch table**

Create `symbols/game_patches.csv` (LF line endings), the rows of survey §9.1:

```
address,name,bytes,reason
0x0013B0A0,cri_lock,A1A0EF250085C0752A566AFE,"deterministic mode: CRI lock hook without ResumeThread of the idle-counter thread 0x0013B180 (spec M4b-D6, survey 9.1)"
0x0013B0E0,cri_unlock,FF0DA0EF25007519A1E0D02700,"deterministic mode: CRI unlock hook without SuspendThread of the idle-counter thread (spec M4b-D6, survey 9.1)"
0x0013B110,cri_server_handshake,56C705A4EF25000100000033F6,"deterministic mode: the server handshake blocks in the kernel between rounds (spec M4b-D6, ruling R5, survey 9.1)"
0x0015FA10,vblank_counter_read,A174512600C3,"deterministic mode: the main loop's mode-1 spin waits for the next field in the kernel (amendment A1, survey 9.1)"
```

In `tools/validate_symbols.py`, add before `CHECKS`:

```python
def check_game_patches(d):
    # Hand-written (M4b plan Task 6): game-code sites deterministic mode replaces with a JMP (spec M4b-D6). `bytes` are
    # the leading bytes the host checks before writing the 5-byte JMP, so at least 5, ending on an instruction boundary
    # (survey section 9.1).
    rows = load(d, "game_patches.csv", ["address", "name", "bytes", "reason"])
    check_sorted("game_patches.csv", rows)
    names = set()
    for r in rows:
        b = r["bytes"]
        if len(b) < 10 or len(b) % 2 or any(c not in "0123456789ABCDEF" for c in b):
            fail(f"game_patches.csv: {r['address']} bytes must be at least 5 upper-case hex bytes")
        if r["name"] in names:
            fail(f"game_patches.csv: {r['name']} appears twice")
        names.add(r["name"])
        if not r["reason"]:
            fail(f"game_patches.csv: {r['address']} has no reason")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "game_patches.csv", "0x0013B0A0", name="cri_lock", bytes="A1A0EF250085C0752A566AFE")
    expect(by_addr, "game_patches.csv", "0x0013B0E0", name="cri_unlock", bytes="FF0DA0EF25007519A1E0D02700")
    expect(by_addr, "game_patches.csv", "0x0013B110", name="cri_server_handshake", bytes="56C705A4EF25000100000033F6")
    expect(by_addr, "game_patches.csv", "0x0015FA10", name="vblank_counter_read", bytes="A174512600C3")
    # No fs: site may sit under a patch: the fs: pass would rewrite bytes the JMP then overwrites.
    fs_header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    fs_sites = [int(s["address"], 16) for s in load(d, "fs_accesses.csv", fs_header)]
    for r in rows:
        start = int(r["address"], 16)
        end = start + len(r["bytes"]) // 2
        for s in fs_sites:
            if start <= s < end:
                fail(f"game_patches.csv: {r['address']} covers the fs: site 0x{s:08X}")
```

and add `check_game_patches` to `CHECKS`. Run `python tools/validate_symbols.py symbols` → `symbols OK`.

- [ ] **Step 2: Write the failing tests**

Append to `tests/host/test_symbol_db.cpp`:

```cpp
TEST_CASE("the symbols folder's game_patches.csv rows load with their bytes (spec M4b-D6)") {
    host::symbols::SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(std::filesystem::path(JSRF_SOURCE_DIR) / "symbols", err), err);
    REQUIRE(db.game_patches().size() == 4);
    const host::symbols::GamePatchSym& lock = db.game_patches()[0];
    CHECK(lock.address == 0x0013B0A0);
    CHECK(lock.name == "cri_lock");
    CHECK(lock.bytes == std::vector<uint8_t>{0xA1, 0xA0, 0xEF, 0x25, 0x00, 0x85, 0xC0, 0x75, 0x2A, 0x56, 0x6A, 0xFE});
    CHECK(db.game_patches()[3].name == "vblank_counter_read");
}
```

(If `test_symbol_db.cpp` builds its own temporary symbol folders for other cases, those folders have no `game_patches.csv`, and `load` must still succeed: the file is optional, below.)

Create `tests/host/test_cri_glue.cpp`:

```cpp
// The CRI glue deterministic mode replaces (spec M4b-D6, amendment A1; survey §9.1), with fake XAPI functions and a
// buffer standing in for CRI's globals. Each case lists the calls the original makes (survey §9.1 listing) minus the
// one deterministic mode drops.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "lockstep/cri_glue.h"

using namespace host::lockstep;

namespace {

// Guest 0x0025E000-0x0027E000: CRI's globals 0x0025EF8C-0x0025EFC4, the handles and saved priority at
// 0x0027D0E0-0x0027D0F8, and D3D's vblank counter 0x00265174.
constexpr uint32_t kWindowBase = 0x0025E000;
constexpr uint32_t kWindowSize = 0x20000;
std::vector<uint8_t> g_window(kWindowSize);
std::vector<std::string> g_calls;
int32_t g_priority_to_report = 0;
int g_resumes_until_clear = -1;   // the fake server clears the flag at this resume; -1: never

uint32_t* dword_at(uint32_t address) {
    REQUIRE((address >= kWindowBase && address + 4 <= kWindowBase + kWindowSize));
    return reinterpret_cast<uint32_t*>(&g_window[address - kWindowBase]);
}

std::string hex(const void* handle) {
    char text[16];
    std::snprintf(text, sizeof text, "%08X", unsigned(uintptr_t(handle)));
    return text;
}

int32_t XBOXAPI fake_get_priority(void* thread) {
    g_calls.push_back("get " + hex(thread));
    return g_priority_to_report;
}

int32_t XBOXAPI fake_set_priority(void* thread, int32_t priority) {
    g_calls.push_back("set " + hex(thread) + " " + std::to_string(priority));
    return 1;
}

uint32_t XBOXAPI fake_resume(void* thread) {
    g_calls.push_back("resume " + hex(thread));
    if (g_resumes_until_clear > 0 && --g_resumes_until_clear == 0) *dword_at(kCriServerFlag) = 0;
    return 1;
}

void XCDECL fake_report_error(uint32_t message) {
    char text[32];
    std::snprintf(text, sizeof text, "error %08X", unsigned(message));
    g_calls.push_back(text);
}

uint64_t g_virtual_now = 0;

void XBOXAPI fake_wait_for_next_field() {
    g_calls.push_back("field");
    ++*dword_at(kVblankCounter);   // the vblank DPC runs at the field start
    g_virtual_now += 16'683'333;   // and the clock moved one field on
}

uint64_t fake_virtual_now() {
    return g_virtual_now;
}

void fake_delay(int64_t relative_100ns) {
    g_calls.push_back("delay " + std::to_string(relative_100ns));
}

void reset(uint32_t handshake_rounds = kHandshakeRounds) {
    std::fill(g_window.begin(), g_window.end(), uint8_t(0));
    g_calls.clear();
    g_resumes_until_clear = -1;
    *dword_at(kCriLockPriority) = 15;                // 0x0013B330's defaults
    *dword_at(kCriServerPriority) = uint32_t(-15);
    *dword_at(kCriServerThread) = 0x1234;            // the server thread's handle
    CriGlueServices s;
    s.get_thread_priority = &fake_get_priority;
    s.set_thread_priority = &fake_set_priority;
    s.resume_thread = &fake_resume;
    s.report_error = &fake_report_error;
    s.wait_for_next_field = &fake_wait_for_next_field;
    s.delay_100ns = &fake_delay;
    s.dword_at = &dword_at;
    s.virtual_now_ns = &fake_virtual_now;
    s.handshake_rounds = handshake_rounds;
    g_virtual_now = 1'000'000;
    set_cri_glue_services(s);
}

}  // namespace

TEST_CASE("cri_lock raises the caller to the lock priority and never resumes the idle counter (0x0013B0A0)") {
    reset();
    g_priority_to_report = 3;
    cri_lock();
    CHECK(g_calls == std::vector<std::string>{"get FFFFFFFE", "set FFFFFFFE 15"});   // -2: the calling thread
    CHECK(*dword_at(kCriSavedPriority) == 3);
    CHECK(*dword_at(kCriLockDepth) == 1);
    g_calls.clear();
    cri_lock();   // nested: only counts
    CHECK(g_calls.empty());
    CHECK(*dword_at(kCriLockDepth) == 2);
}

TEST_CASE("cri_unlock restores the saved priority on the outermost unlock and never suspends (0x0013B0E0)") {
    reset();
    *dword_at(kCriLockDepth) = 2;
    *dword_at(kCriSavedPriority) = 3;
    cri_unlock();
    CHECK(g_calls.empty());
    CHECK(*dword_at(kCriLockDepth) == 1);
    cri_unlock();
    CHECK(g_calls == std::vector<std::string>{"set FFFFFFFE 3"});
    CHECK(*dword_at(kCriLockDepth) == 0);
}

TEST_CASE("cri_server_handshake resumes the boosted server until it clears the flag, with kernel delays between rounds") {
    reset();
    g_resumes_until_clear = 3;
    cri_server_handshake();
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234",   // the flag is clear now
        "set 00001234 -15"};                   // back to the server's own priority
    CHECK(g_calls == expected);
}

TEST_CASE("cri_server_handshake reports the original's error when the rounds run out (0x0013B150)") {
    reset(/*handshake_rounds=*/3);
    cri_server_handshake();
    const std::vector<std::string> expected = {
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234", "delay -1000",
        "set 00001234 15", "resume 00001234",
        "error 001DF060", "set 00001234 -15"};
    CHECK(g_calls == expected);
}

TEST_CASE("vblank_counter_read returns at once when the counter may already have moved (pre-flight P2)") {
    reset();
    *dword_at(kVblankCounter) = 41;
    CHECK(vblank_counter_read() == 41);   // the first call: no wait
    CHECK(g_calls.empty());
    g_virtual_now += 1000;                // virtual time moved (the frame ran on): the counter may have moved
    CHECK(vblank_counter_read() == 41);
    CHECK(g_calls.empty());
}

TEST_CASE("vblank_counter_read called again with the clock unchanged waits for the next field (amendment A1)") {
    reset();
    *dword_at(kVblankCounter) = 41;
    CHECK(vblank_counter_read() == 41);   // the caller compares with game+0x87D0 and spins
    CHECK(vblank_counter_read() == 42);   // nothing ran in between: wait for the field, which moved the counter
    CHECK(g_calls == std::vector<std::string>{"field"});
    g_virtual_now += 1000;                // the game ran its next tick
    CHECK(vblank_counter_read() == 42);   // the clock moved since the last return: no wait
    CHECK(g_calls == std::vector<std::string>{"field"});
}

TEST_CASE("the replacement table names exactly the four game_patches.csv rows") {
    const std::vector<GameReplacement>& table = deterministic_game_replacements();
    REQUIRE(table.size() == 4);
    CHECK(std::string(table[0].name) == "cri_lock");
    CHECK(table[0].function == reinterpret_cast<const void*>(&cri_lock));
    CHECK(std::string(table[1].name) == "cri_unlock");
    CHECK(std::string(table[2].name) == "cri_server_handshake");
    CHECK(std::string(table[3].name) == "vblank_counter_read");
}
```

Create `tests/host/test_game_patches.cpp`:

```cpp
// Byte-checked JMP patches for game code (spec M4b-D6), on a buffer standing in for the mapped XBE.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "lockstep/game_patches.h"
#include "patch/x86.h"

using namespace host;

namespace {

constexpr uint32_t kVa = 0x0013B000;
void XCDECL target_function() {}

struct FakeImage {
    std::vector<uint8_t> bytes = std::vector<uint8_t>(0x1000, 0x90);
    loader::VaSpan span() { return loader::VaSpan{bytes.data(), kVa, uint32_t(bytes.size())}; }
    uint8_t* at(uint32_t va) { return bytes.data() + (va - kVa); }
};

symbols::GamePatchSym row(uint32_t address, const char* name, std::vector<uint8_t> b) {
    return symbols::GamePatchSym{address, name, std::move(b), "test"};
}

}  // namespace

TEST_CASE("apply_game_patches checks the row's bytes, then writes a JMP to the replacement") {
    FakeImage image;
    const std::vector<uint8_t> original = {0xA1, 0xA0, 0xEF, 0x25, 0x00, 0x85, 0xC0};
    std::memcpy(image.at(0x0013B0A0), original.data(), original.size());
    const std::vector<symbols::GamePatchSym> rows = {row(0x0013B0A0, "cri_lock", original)};
    const std::vector<lockstep::GameReplacement> table = {{"cri_lock", reinterpret_cast<const void*>(&target_function)}};
    std::string err;
    std::vector<patch::PatchRecord> log;
    REQUIRE_MESSAGE(lockstep::apply_game_patches(rows, table, image.span(), err, &log), err);
    const uint8_t* site = image.at(0x0013B0A0);
    CHECK(site[0] == patch::kOpJmpRel32);
    int32_t rel = 0;
    std::memcpy(&rel, site + 1, 4);
    CHECK(uint32_t(uintptr_t(site) + 5 + uint32_t(rel)) == uint32_t(uintptr_t(&target_function)));
    CHECK(site[5] == 0x85);   // only the JMP's 5 bytes change
    REQUIRE(log.size() == 1);
    CHECK(log[0].address == 0x0013B0A0);
    CHECK(log[0].original == std::vector<uint8_t>(original.begin(), original.begin() + 5));
    // A second application finds E9 where the row says A1, and refuses.
    CHECK_FALSE(lockstep::apply_game_patches(rows, table, image.span(), err));
    CHECK(err.find("cri_lock") != std::string::npos);
    CHECK(err.find("expected A1A0EF250085C0") != std::string::npos);
}

TEST_CASE("apply_game_patches refuses a replacement without a row, and a row without a replacement") {
    FakeImage image;
    std::string err;
    const std::vector<lockstep::GameReplacement> table = {{"cri_lock", reinterpret_cast<const void*>(&target_function)}};
    CHECK_FALSE(lockstep::apply_game_patches({}, table, image.span(), err));
    CHECK(err == "symbols/game_patches.csv has no row named cri_lock");
    const std::vector<symbols::GamePatchSym> rows = {row(0x0013B0A0, "cri_lock", {0x90, 0x90, 0x90, 0x90, 0x90}),
                                                     row(0x0013B0E0, "cri_unlock", {0x90, 0x90, 0x90, 0x90, 0x90})};
    CHECK_FALSE(lockstep::apply_game_patches(rows, table, image.span(), err));
    CHECK(err == "symbols/game_patches.csv row cri_unlock has no replacement");
}
```

Create `tests/host/test_lockstep_watchdog.cpp`:

```cpp
// The token watchdog's decision (spec M4b-D10, amendment A2): stuck after the limit with no hand-off and no clock move,
// while a thread holds the token and is not pacing.
#include <doctest/doctest.h>

#include "lockstep/watchdog.h"

using host::lockstep::WatchdogLogic;

TEST_CASE("the watchdog fires after the limit without progress, and progress or pacing restarts it") {
    WatchdogLogic w(10'000);
    xkrnl::LockstepProgress p;
    p.progress = 5;
    p.has_holder = true;
    p.holder_id = 8;
    CHECK_FALSE(w.stuck(p, 0));
    CHECK_FALSE(w.stuck(p, 9'999));
    CHECK(w.stuck(p, 10'000));
    p.progress = 6;                    // a hand-off or a clock move
    CHECK_FALSE(w.stuck(p, 10'001));
    CHECK_FALSE(w.stuck(p, 20'000));
    CHECK(w.stuck(p, 20'001));
    p.pacing = true;                   // a paced holder sleeping until host time catches up is not stuck
    CHECK_FALSE(w.stuck(p, 40'000));
    p.pacing = false;
    CHECK_FALSE(w.stuck(p, 40'001));   // the limit counts from here
    CHECK(w.stuck(p, 50'001));
    p.has_holder = false;              // an idle token is the deadlock report's business
    CHECK_FALSE(w.stuck(p, 90'000));
}

TEST_CASE("the watchdog line names the thread, the EIP and its symbol (spec M4b-D10)") {
    CHECK(host::lockstep::format_stuck_line(8, 0x0013B190, "FUN_0013b180+0x10") ==
          "lockstep: token held by thread 8 for 10 s at EIP 0x0013B190 [FUN_0013b180+0x10]");
}
```

Append to `tests/xplat/test_xplat.cpp`:

```cpp
namespace {
struct Spinner {
    std::atomic<uint64_t> id{0};
    std::atomic<uint64_t> turns{0};
    std::atomic<bool> stop{false};
};
int spin(void* arg) {
    auto* s = static_cast<Spinner*>(arg);
    s->id = xplat_thread_current_id();
    while (!s->stop) ++s->turns;
    return 0;
}
}  // namespace

TEST_CASE("xplat_thread_sample_pc reads another thread's instruction pointer and lets it run on (spec M4b-D10)") {
    Spinner s;
    xplat_thread* t = xplat_thread_create(&spin, &s, 0, "spinner");
    REQUIRE(t != nullptr);
    while (s.id == 0) xplat_yield();
    uint64_t pc = 0;
    CHECK(xplat_thread_sample_pc(s.id, &pc) == 1);
    CHECK(pc != 0);
    const uint64_t before = s.turns;
    while (s.turns == before) xplat_yield();   // resumed: it keeps counting
    s.stop = true;
    xplat_thread_join(t);
    CHECK(xplat_thread_sample_pc(0, &pc) == 0);   // no thread has id 0
}
```

(include `<atomic>` if the file lacks it.)

Append to `tests/host/test_render_loop.cpp`:

```cpp
TEST_CASE("with a deadline clock, --run-for counts that clock and not host time (plan ruling R10)") {
    auto backend = rhi::create_null_backend();
    rhi::FrameQueue queue(2);
    Fake fake;
    host::RenderLoopHooks h = fake.hooks();
    uint64_t virtual_now = 0;
    h.deadline_now_ns = [&virtual_now] { return virtual_now += 10'000'000; };   // 10 ms of virtual time per look
    const host::LoopResult r = host::run_render_loop(*backend, queue, h, 50'000'000);
    CHECK(r.end == host::LoopEnd::RunForElapsed);
    CHECK(virtual_now == 50'000'000);   // the fifth look reached the deadline
}
```

Append to `tests/host/test_log_cli.cpp`:

```cpp
TEST_CASE("parse_cli reads --deterministic and --unpaced, and --unpaced needs --deterministic (spec M4b-D3)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--deterministic", a4[] = "--unpaced";
        char* argv[] = {a0, a1, a2, a3, a4};
        auto o = host::parse_cli(5, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->deterministic);
        CHECK(o->unpaced);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK_FALSE(o->deterministic);
        CHECK_FALSE(o->unpaced);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe", a3[] = "--unpaced";
        char* argv[] = {a0, a1, a2, a3};
        CHECK_FALSE(host::parse_cli(4, argv, exe, err));
        CHECK(err == "--unpaced needs --deterministic");
    }
}
```

In `tests/CMakeLists.txt`, add `host/test_cri_glue.cpp host/test_game_patches.cpp host/test_lockstep_watchdog.cpp` to the `JSRF_BUILD_HOST` unit-test sources.

- [ ] **Step 3: Run the build to see it fail**

`build.ps1 -Preset win-x86-debug -NoTest`. Expected: compile errors (`lockstep/cri_glue.h`, `game_patches()`, `xplat_thread_sample_pc`, `deadline_now_ns`, `Options::deterministic` do not exist).

- [ ] **Step 4: The EIP sample in xplat**

`xplat.h`, in the threads section:

```c
/* Suspends the thread whose xplat_thread_current_id() is `thread_id`, reads its instruction pointer into *pc and
 * resumes it (per-OS: SDL3 cannot read another thread's registers). 1 on success, 0 if there is no such thread or its
 * registers cannot be read. For diagnostics (the lockstep watchdog, spec M4b-D10): the thread stops for a moment
 * wherever it is. */
int xplat_thread_sample_pc(uint64_t thread_id, uint64_t* pc);
```

`libs/xplat/src/win32/thread_sample.cpp`:

```cpp
// Why this is per-OS: SDL3 has no API for another thread's registers. The lockstep watchdog (spec M4b-D10) names the
// instruction a guest thread holding the run token is stuck at. SDL's thread id on Windows is GetCurrentThreadId()
// (SDL_GetCurrentThreadID), which OpenThread takes.
#include <windows.h>

#include "xplat/xplat.h"

extern "C" int xplat_thread_sample_pc(uint64_t thread_id, uint64_t* pc) {
    HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE,
                               DWORD(thread_id));
    if (!thread) return 0;
    int ok = 0;
    // GetThreadContext of a running thread is unreliable: it must be suspended while its registers are read.
    if (SuspendThread(thread) != DWORD(-1)) {
        CONTEXT context{};
        context.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &context)) {
#if defined(_M_IX86)
            *pc = context.Eip;
#else
            *pc = context.Rip;
#endif
            ok = 1;
        }
        ResumeThread(thread);
    }
    CloseHandle(thread);
    return ok;
}
```

`libs/xplat/src/posix/thread_sample.cpp`:

```cpp
// Why this is per-OS: see src/win32/thread_sample.cpp. Not implemented on POSIX yet: the watchdog then logs EIP 0.
#include "xplat/xplat.h"

extern "C" int xplat_thread_sample_pc(uint64_t, uint64_t*) {
    return 0;
}
```

Add each to its list in `libs/xplat/CMakeLists.txt`.

- [ ] **Step 5: The symbol table row type**

`symbol_db.h` (the field order is the one the tests' aggregate initialisers use):

```cpp
// One row of game_patches.csv (hand-written, spec M4b-D6): a game-code site deterministic mode replaces with a JMP.
// `bytes` are the original leading bytes (at least 5), checked before the JMP is written.
struct GamePatchSym {
    uint32_t address = 0;
    std::string name;
    std::vector<uint8_t> bytes;
    std::string reason;
};
```

and in `SymbolDb`: `const std::vector<GamePatchSym>& game_patches() const { return game_patches_; }`, member `std::vector<GamePatchSym> game_patches_;`; update `load`'s comment ("...and game_patches.csv if it exists"). In `symbol_db.cpp`'s `load`, clear it with the others and at the end:

```cpp
    // game_patches.csv is optional: only deterministic mode needs it (boot refuses --deterministic without its rows).
    if (std::filesystem::exists(dir / "game_patches.csv")) {
        if (!open_table(dir, "game_patches.csv", {"address", "name", "bytes", "reason"}, t, c, err)) return false;
        for (const auto& r : t.rows) {
            GamePatchSym g;
            if (!u32_field(r[c[0]], g.address, "game_patches.csv", err)) return false;
            g.name = r[c[1]];
            if (!parse_hex_bytes(r[c[2]], g.bytes)) {
                err = "game_patches.csv: bad bytes for " + g.name;
                return false;
            }
            g.reason = r[c[3]];
            game_patches_.push_back(std::move(g));
        }
    }
```

- [ ] **Step 6: The glue and its patch table**

Create `host/lockstep/cri_glue.h`:

```cpp
#pragma once
// The CRI glue deterministic mode replaces (spec M4b-D6, amendment A1; survey §9.1). Under the run token the token
// passes only inside the kernel, so a guest spin with no kernel call that waits for another guest thread (or a DPC)
// would hold it forever:
//   - CRI's lock hooks 0x0013B0A0 / 0x0013B0E0 resume and suspend the idle-counter thread 0x0013B180, which then spins
//     `while (![0x25EFC0]) ++[0x25EFA8];` without a kernel call (0x25EFA8 is read only by that loop). Their
//     replacements do everything else the originals do and leave that thread suspended for good.
//   - The server handshake 0x0013B110 spins up to 200,000,000 rounds on [0x25EFA4]; its replacement blocks in the
//     kernel between rounds (plan ruling R5).
//   - The main loop's pacing mode game+0x94 == 1 (0x00013A80) spins on 0x0015FA10, the vblank counter; its
//     replacement returns the counter at once when virtual time has moved since its last return, and waits for the
//     next field in the kernel when it is called again with the clock unchanged (the caller is spinning; pre-flight P2).
// The replacements call the game's own XAPI functions (plan ruling R6) and reach CRI's globals through
// CriGlueServices, so the unit tests can give fakes. The host installs them only with --deterministic.
#include <xkrnl/callconv.h>

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "symbols/symbol_db.h"

namespace host::lockstep {

// Guest addresses (survey §9.1).
constexpr uint32_t kCriLockDepth = 0x0025EFA0;        // the CRI lock's nesting count
constexpr uint32_t kCriLockPriority = 0x0025EF8C;     // the priority the lock holder runs at (15, set by 0x0013B330)
constexpr uint32_t kCriServerFlag = 0x0025EFA4;       // 1 while a server request is pending; the server clears it
constexpr uint32_t kCriServerPriority = 0x0025EF9C;   // the server thread's own priority (-15)
constexpr uint32_t kCriSavedPriority = 0x0027D0F8;    // the lock holder's priority before it took the lock
constexpr uint32_t kCriServerThread = 0x0027D0E8;     // the ADX/SVM server thread's handle
constexpr uint32_t kCriHandshakeError = 0x001DF060;   // the message 0x0013B110 reports when the server never answers
constexpr uint32_t kVblankCounter = 0x00265174;       // D3D's vblank count, incremented by the vblank callback 0x0015F9D0
constexpr uint32_t kHandshakeRounds = 200'000'000;    // 0x0BEBC200, the original's bound (CMP ESI at 0x0013B148)
constexpr int64_t kHandshakeRetry100ns = -1000;       // 100 us of virtual time between rounds (plan ruling R5)
// The game functions the glue calls (survey §9.2): stdcall from their RET n, cdecl for the error report.
constexpr uint32_t kGetThreadPriority = 0x00147D12;   // RET 4
constexpr uint32_t kSetThreadPriority = 0x00147CC0;   // RET 8
constexpr uint32_t kResumeThread = 0x00147DD2;        // RET 4 (xdk.csv: xapi__FUN_00147DD2)
constexpr uint32_t kCriReportError = 0x00141BF0;      // cdecl: its caller pops the argument (0x0013B163)

struct CriGlueServices {
    int32_t(XBOXAPI* get_thread_priority)(void* thread) = nullptr;
    int32_t(XBOXAPI* set_thread_priority)(void* thread, int32_t priority) = nullptr;
    uint32_t(XBOXAPI* resume_thread)(void* thread) = nullptr;
    void(XCDECL* report_error)(uint32_t message) = nullptr;
    void(XBOXAPI* wait_for_next_field)() = nullptr;    // jsrf.exe: xd3d8::D3DDevice_BlockUntilVerticalBlank
    void (*delay_100ns)(int64_t relative) = nullptr;   // jsrf.exe: a kernel-mode, non-alertable KeDelayExecutionThread
    uint64_t (*virtual_now_ns)() = nullptr;            // jsrf.exe: xkrnl::virtual_clock_now_ns (does not step it)
    uint32_t* (*dword_at)(uint32_t guest_address) = nullptr;   // jsrf.exe: the identity (the XBE is mapped in place)
    uint32_t handshake_rounds = kHandshakeRounds;      // tests use a small bound
};
// Also forgets vblank_counter_read's last return (a fresh start for each test).
void set_cri_glue_services(const CriGlueServices& services);
// jsrf.exe's services: the game's own functions at their addresses, checked against xdk.csv's names.
std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb& symbols, std::string& err);

// The replacements: no arguments, `RET` (C3) like the originals (survey §9.1).
void XCDECL cri_lock();                  // 0x0013B0A0
void XCDECL cri_unlock();                // 0x0013B0E0
void XCDECL cri_server_handshake();      // 0x0013B110
uint32_t XCDECL vblank_counter_read();   // 0x0015FA10, returns in EAX

// One replacement per symbols/game_patches.csv row, matched by name.
struct GameReplacement {
    const char* name;
    const void* function;
};
const std::vector<GameReplacement>& deterministic_game_replacements();

}  // namespace host::lockstep
```

Create `host/lockstep/cri_glue.cpp`:

```cpp
#include "lockstep/cri_glue.h"

#include <xd3d8/xd3d8.h>
#include <xkrnl/functions.h>

namespace host::lockstep {
namespace {

CriGlueServices g;
// The virtual time at which vblank_counter_read last returned (pre-flight P2); nullopt before its first call.
std::optional<uint64_t> g_counter_read_ns;

uint32_t& dword(uint32_t address) {
    return *g.dword_at(address);
}

void* handle_at(uint32_t address) {
    return reinterpret_cast<void*>(uintptr_t(dword(address)));
}

// XAPI's pseudo handle for the calling thread: the originals push -2 (0x0013B0AA, 0x0013B0FA).
void* calling_thread() {
    return reinterpret_cast<void*>(uintptr_t(0xFFFFFFFEu));
}

}  // namespace

void set_cri_glue_services(const CriGlueServices& services) {
    g = services;
    g_counter_read_ns.reset();
}

// 0x0013B0A0. Outermost lock: saved = GetThreadPriority(current); SetThreadPriority(current, [0x25EF8C]);
// [0x27D0F8] = saved; ResumeThread([0x27D0E0]); then, nested or not, ++[0x25EFA0]. The ResumeThread is left out: the
// idle counter it would start never makes a kernel call (survey §9.1).
void XCDECL cri_lock() {
    if (dword(kCriLockDepth) == 0) {
        const int32_t saved = g.get_thread_priority(calling_thread());
        g.set_thread_priority(calling_thread(), int32_t(dword(kCriLockPriority)));
        dword(kCriSavedPriority) = uint32_t(saved);
    }
    ++dword(kCriLockDepth);
}

// 0x0013B0E0. --[0x25EFA0]; when it reaches 0: SuspendThread([0x27D0E0]); SetThreadPriority(current, [0x27D0F8]). The
// SuspendThread is left out with the ResumeThread above.
void XCDECL cri_unlock() {
    if (--dword(kCriLockDepth) == 0) g.set_thread_priority(calling_thread(), int32_t(dword(kCriSavedPriority)));
}

// 0x0013B110. [0x25EFA4] = 1; each round raises the server to the lock priority and resumes it, until the server
// clears the flag or the rounds run out (then CRI's error report); finally the server's own priority again. The
// original spins with no kernel call between rounds; here a 100 us kernel delay lets the run token pass (ruling R5).
void XCDECL cri_server_handshake() {
    dword(kCriServerFlag) = 1;
    uint32_t rounds = 0;
    for (;;) {
        g.set_thread_priority(handle_at(kCriServerThread), int32_t(dword(kCriLockPriority)));
        g.resume_thread(handle_at(kCriServerThread));
        if (dword(kCriServerFlag) == 0) break;
        if (++rounds >= g.handshake_rounds) break;
        g.delay_100ns(kHandshakeRetry100ns);
    }
    if (rounds == g.handshake_rounds) g.report_error(kCriHandshakeError);
    g.set_thread_priority(handle_at(kCriServerThread), int32_t(dword(kCriServerPriority)));
}

// 0x0015FA10: `MOV EAX,[0x00265174]; RET`. Its only caller (0x00013F36 in 0x00013A80) spins until the value differs
// from game+0x87D0, which on the Xbox happens at the next vblank interrupt. Under the run token nothing else runs while
// it spins, so (pre-flight P2): if virtual time has moved since the last return, the counter may already have moved
// too (a frame that overran) and is returned at once, as the original's loop would exit at once; a call with the clock
// unchanged means the caller is spinning, and waiting for the next field in the kernel makes that its last round.
uint32_t XCDECL vblank_counter_read() {
    if (g_counter_read_ns && *g_counter_read_ns == g.virtual_now_ns()) g.wait_for_next_field();
    g_counter_read_ns = g.virtual_now_ns();
    return dword(kVblankCounter);
}

const std::vector<GameReplacement>& deterministic_game_replacements() {
    static const std::vector<GameReplacement> table = {
        {"cri_lock", reinterpret_cast<const void*>(&cri_lock)},
        {"cri_unlock", reinterpret_cast<const void*>(&cri_unlock)},
        {"cri_server_handshake", reinterpret_cast<const void*>(&cri_server_handshake)},
        {"vblank_counter_read", reinterpret_cast<const void*>(&vblank_counter_read)},
    };
    return table;
}

std::optional<CriGlueServices> jsrf_cri_glue_services(const symbols::SymbolDb& symbols, std::string& err) {
    // The three XAPI functions run natively in the mapped XBE; their xdk.csv rows must be where survey §9.2 found them.
    const struct { uint32_t address; const char* name; } expected[] = {
        {kGetThreadPriority, "GetThreadPriority"}, {kSetThreadPriority, "SetThreadPriority"},
        {kResumeThread, "xapi__FUN_00147DD2"}};
    for (const auto& e : expected) {
        bool found = false;
        for (const symbols::XdkSym& x : symbols.xdk()) found = found || (x.address == e.address && x.name == e.name);
        if (!found) {
            err = std::string("xdk.csv has no ") + e.name + " row at the address the CRI glue calls (survey section 9.2)";
            return std::nullopt;
        }
    }
    CriGlueServices s;
    s.get_thread_priority = reinterpret_cast<int32_t(XBOXAPI*)(void*)>(uintptr_t(kGetThreadPriority));
    s.set_thread_priority = reinterpret_cast<int32_t(XBOXAPI*)(void*, int32_t)>(uintptr_t(kSetThreadPriority));
    s.resume_thread = reinterpret_cast<uint32_t(XBOXAPI*)(void*)>(uintptr_t(kResumeThread));
    s.report_error = reinterpret_cast<void(XCDECL*)(uint32_t)>(uintptr_t(kCriReportError));
    s.wait_for_next_field = &xd3d8::D3DDevice_BlockUntilVerticalBlank;
    s.delay_100ns = [](int64_t relative) {
        xkrnl::LARGE_INTEGER interval;
        interval.QuadPart = relative;
        xkrnl::KeDelayExecutionThread(xkrnl::kKernelMode, xkrnl::FALSE, &interval);
    };
    s.dword_at = [](uint32_t address) { return reinterpret_cast<uint32_t*>(uintptr_t(address)); };
    s.virtual_now_ns = [] { return xkrnl::virtual_clock_now_ns().value_or(0); };
    return s;
}

}  // namespace host::lockstep
```

**If survey §9.1 records "ECX/EDX live at 0x00013F36"** (Task 2 Step 3, pre-flight P2), `vblank_counter_read` is installed through a thunk that keeps those registers as the original did; otherwise skip this paragraph. Create `host/lockstep/cri_glue_thunk.cpp` (x86 only, added to `jsrf_host_core`):

```cpp
// The original 0x0015FA10 clobbers only EAX, and its caller at 0x00013F36 keeps ECX/EDX live across the CALL (survey
// §9.1). The C++ replacement may clobber both (cdecl), so the patch jumps here instead: save them, call it, restore.
#include "lockstep/cri_glue.h"

extern "C" uint32_t XCDECL jsrf_vblank_counter_read() {
    return host::lockstep::vblank_counter_read();
}

extern "C" __declspec(naked) void jsrf_vblank_counter_read_thunk() {
    __asm {
        push ecx
        push edx
        call jsrf_vblank_counter_read
        pop edx
        pop ecx
        ret
    }
}
```

declare `extern "C" void jsrf_vblank_counter_read_thunk();` in `cri_glue.h`, and point the `vblank_counter_read` row of `deterministic_game_replacements()` at it; the replacement-table test then checks that pointer instead.

Create `host/lockstep/game_patches.h`:

```cpp
#pragma once
// Game-code patches (spec M4b-D6): for each replacement, the symbols/game_patches.csv row of the same name gives the
// address and the original leading bytes; the bytes are checked, then a JMP rel32 to the replacement overwrites the
// first 5. A minimal table that the M7 game-code replacement mechanism (umbrella spec §6.4) absorbs later.
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "lockstep/cri_glue.h"
#include "patch/redirect.h"
#include "symbols/symbol_db.h"

namespace host::lockstep {

// False with err set when a replacement has no row, a row has no replacement, a row has fewer than 5 bytes or lies
// outside `mem`, or the bytes in memory differ (which also rejects a second application). `log` receives the 5
// original bytes of each JMP.
bool apply_game_patches(const std::vector<symbols::GamePatchSym>& rows, const std::vector<GameReplacement>& replacements,
                        loader::VaSpan mem, std::string& err, std::vector<patch::PatchRecord>* log = nullptr);

}  // namespace host::lockstep
```

Create `host/lockstep/game_patches.cpp`:

```cpp
#include "lockstep/game_patches.h"

#include <cstring>

#include "patch/exec_arena.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::lockstep {
namespace {

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s.push_back(digits[p[i] >> 4]);
        s.push_back(digits[p[i] & 15]);
    }
    return s;
}

const symbols::GamePatchSym* row_named(const std::vector<symbols::GamePatchSym>& rows, const std::string& name) {
    for (const symbols::GamePatchSym& r : rows) {
        if (r.name == name) return &r;
    }
    return nullptr;
}

}  // namespace

bool apply_game_patches(const std::vector<symbols::GamePatchSym>& rows, const std::vector<GameReplacement>& replacements,
                        loader::VaSpan mem, std::string& err, std::vector<patch::PatchRecord>* log) {
    for (const symbols::GamePatchSym& r : rows) {
        bool used = false;
        for (const GameReplacement& g : replacements) used = used || r.name == g.name;
        if (!used) {
            err = "symbols/game_patches.csv row " + r.name + " has no replacement";
            return false;
        }
    }
    for (const GameReplacement& g : replacements) {
        const symbols::GamePatchSym* r = row_named(rows, g.name);
        if (!r) {
            err = std::string("symbols/game_patches.csv has no row named ") + g.name;
            return false;
        }
        uint8_t* p = mem.ptr(r->address, uint32_t(r->bytes.size()));
        if (!p || r->bytes.size() < 5) {
            err = "game patch " + r->name + " at " + symbols::hex8(r->address) + " cannot be patched";
            return false;
        }
        if (std::memcmp(p, r->bytes.data(), r->bytes.size()) != 0) {
            err = "game patch " + r->name + " at " + symbols::hex8(r->address) + ": expected " +
                  hex_bytes(r->bytes.data(), r->bytes.size()) + ", found " + hex_bytes(p, r->bytes.size());
            return false;
        }
        const auto jmp = patch::encode_rel32(patch::kOpJmpRel32, uintptr_t(p), uintptr_t(g.function));
        if (log) log->push_back({r->address, std::vector<uint8_t>(p, p + jmp.size())});
        patch::write_with_nops(p, jmp, jmp.size());
        patch::flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::lockstep
```

(`symbols::hex8` is declared in `host/symbols/csv.h`.)

- [ ] **Step 7: The watchdog**

Create `host/lockstep/watchdog.h`:

```cpp
#pragma once
// The run token's watchdog (spec M4b-D10, amendment A2; plan ruling R11). A guest spin with no kernel call (risk
// M4b-R1) would hold the token forever and hang the run silently. A host thread checks every kWatchdogPollNs that the
// token made progress (a hand-off or a clock move) within kWatchdogLimitNs of host time; if not, it names the holder's
// instruction pointer and ends the process with exit code 4.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <string>

#include "symbols/symbol_db.h"

namespace host::lockstep {

constexpr uint64_t kWatchdogLimitNs = 10'000'000'000;   // spec M4b-D10: 10 s
constexpr uint64_t kWatchdogPollNs = 250'000'000;

// The decision alone, so it can be tested without threads.
class WatchdogLogic {
public:
    explicit WatchdogLogic(uint64_t limit_ns = kWatchdogLimitNs) : limit_ns_(limit_ns) {}
    // True once `limit_ns` of host time has passed with the same progress count while a thread held the token and
    // was not pacing. Any change (or no holder, or pacing) restarts the count from `now_ns`.
    bool stuck(const xkrnl::LockstepProgress& p, uint64_t now_ns);

private:
    uint64_t limit_ns_;
    bool seen_ = false;
    uint64_t last_progress_ = 0;
    uint64_t since_ns_ = 0;
};

// "lockstep: token held by thread <id> for 10 s at EIP 0x<eip> [<symbol>]" (spec M4b-D10).
std::string format_stuck_line(uint32_t thread_id, uint32_t eip, const std::string& symbol);

// Starts the watchdog's host thread (deterministic mode). It runs until the process ends.
void start_watchdog(xkrnl::Kernel& kernel, const symbols::SymbolDb& symbols);

}  // namespace host::lockstep
```

Create `host/lockstep/watchdog.cpp`:

```cpp
#include "lockstep/watchdog.h"

#include <xplat/xplat.h>

#include <cstdio>

#include "log.h"
#include "runtime/guest_exit.h"

namespace host::lockstep {
namespace {

struct WatchdogContext {
    xkrnl::Kernel* kernel;
    const symbols::SymbolDb* symbols;
};

int watchdog_main(void* arg) {
    const auto* context = static_cast<const WatchdogContext*>(arg);
    WatchdogLogic logic;
    for (;;) {
        xplat_sleep_ns(kWatchdogPollNs);
        const std::optional<xkrnl::LockstepProgress> p = context->kernel->lockstep_progress();
        if (!p || !logic.stuck(*p, xplat_monotonic_ns())) continue;
        uint64_t pc = 0;
        xplat_thread_sample_pc(p->holder_host_thread, &pc);   // 0 if it cannot be read
        const uint32_t eip = uint32_t(pc);
        log::write(log::Level::Error, "%s",
                   format_stuck_line(p->holder_id, eip, context->symbols->describe(eip)).c_str());
        runtime::end_process(4, "lockstep: stopped by the watchdog (exit code 4)");
    }
}

}  // namespace

bool WatchdogLogic::stuck(const xkrnl::LockstepProgress& p, uint64_t now_ns) {
    if (!seen_ || p.progress != last_progress_ || !p.has_holder || p.pacing) {
        seen_ = true;
        last_progress_ = p.progress;
        since_ns_ = now_ns;
        return false;
    }
    return now_ns - since_ns_ >= limit_ns_;
}

std::string format_stuck_line(uint32_t thread_id, uint32_t eip, const std::string& symbol) {
    char text[200];
    std::snprintf(text, sizeof text, "lockstep: token held by thread %u for %u s at EIP 0x%08X [%s]", thread_id,
                  unsigned(kWatchdogLimitNs / 1'000'000'000), eip, symbol.c_str());
    return text;
}

void start_watchdog(xkrnl::Kernel& kernel, const symbols::SymbolDb& symbols) {
    // Never freed: the thread runs until the process ends (like the host runtime, HostRuntime::create).
    auto* context = new WatchdogContext{&kernel, &symbols};
    xplat_thread* thread = xplat_thread_create(&watchdog_main, context, 0, "lockstep watchdog");
    if (thread) xplat_thread_detach(thread);
    else log::write(log::Level::Warn, "lockstep: cannot start the watchdog thread; a stuck token would hang silently");
}

}  // namespace host::lockstep
```

Add `lockstep/cri_glue.cpp lockstep/game_patches.cpp lockstep/watchdog.cpp` to `jsrf_host_core` in `host/CMakeLists.txt`.

- [ ] **Step 8: The options, the render loop and boot**

`cli.h`, in `Options`:

```cpp
    bool deterministic = false;   // --deterministic: virtual clock, run token, CRI glue (spec M4b-D3)
    bool unpaced = false;         // --unpaced: virtual time as fast as the host can run it (needs --deterministic)
```

`cli.cpp`: two flags next to `--hidden-window` (`o.deterministic = true; continue;`, `o.unpaced = true; continue;`), and after the loop: `if (o.unpaced && !o.deterministic) { err = "--unpaced needs --deterministic"; return std::nullopt; }`. Extend `kUsage`'s second line with `[--deterministic [--unpaced]]`.

`render_loop.h`, in `RenderLoopHooks`:

```cpp
    // The clock --run-for's deadline is counted on; empty: now_ns. Deterministic mode passes the kernel's virtual
    // time (plan ruling R10).
    std::function<uint64_t()> deadline_now_ns;
```

`render_loop.cpp`: replace `if (deadline_ns != 0 && now >= deadline_ns)` with

```cpp
        const uint64_t deadline_now = hooks.deadline_now_ns ? hooks.deadline_now_ns() : now;
        if (deadline_ns != 0 && deadline_now >= deadline_ns) {
```

`boot.cpp`:
1. Includes `lockstep/cri_glue.h`, `lockstep/game_patches.h`, `lockstep/watchdog.h`. In the anonymous namespace:

```cpp
// The kernel's deadlock report (spec M4b-D5, amendment A11): it has logged `lockstep: deadlock ...` already.
void on_lockstep_failed(const char*) {
    runtime::end_process(4, "lockstep: stopped (exit code 4)");
}
```

2. Before `rt.create_kernel(...)`:

```cpp
    // Deterministic mode (spec M4b-D3) needs the fixed arena (M4b-D2): only then does every run lay memory out alike.
    if (o.deterministic && !arena.fixed)
        return fail("lockstep: --deterministic needs the guest arena at 0x10000000, which was unavailable (see the "
                    "arena: lines above)");
    kernel_config.deterministic = o.deterministic;
    kernel_config.paced = !o.unpaced;
```

and pass the hook: `xkrnl::HostHooks{&runtime::set_current_fake_kpcr, &kernel_log, &on_lockstep_failed}`.

3. After `apply_xdk_plan` succeeds (before the kernel-thunk pass):

```cpp
    // Spec M4b-D6: deterministic mode replaces the CRI glue that would spin with the run token held (survey §9.1).
    if (o.deterministic) {
        const std::optional<lockstep::CriGlueServices> glue = lockstep::jsrf_cri_glue_services(syms, err);
        if (!glue) return fail("lockstep: " + err);
        lockstep::set_cri_glue_services(*glue);
        if (!lockstep::apply_game_patches(syms.game_patches(), lockstep::deterministic_game_replacements(), mem, err,
                                          &rt.patch_log()))
            return fail("lockstep: " + err + " (" + cert + ")");
        log::write(log::Level::Info, "lockstep: deterministic mode, %s", o.unpaced ? "unpaced" : "paced");
    }
```

4. After `start_entry_thread` succeeds: `if (o.deterministic) lockstep::start_watchdog(rt.kernel(), syms);`

5. The render loop's deadline: replace the `deadline` line with

```cpp
    // Plan ruling R10: deterministic --run-for counts virtual seconds since the kernel started.
    if (o.deterministic) hooks.deadline_now_ns = [&rt] { return rt.kernel().virtual_time_ns().value_or(0); };
    const uint64_t run_for_ns = uint64_t(o.run_for_seconds) * 1'000'000'000;
    const uint64_t deadline = !o.run_for_seconds ? 0 : o.deterministic ? run_for_ns : boot_start_ns + run_for_ns;
```

Update `boot.h`'s exit-code comment: "4: lockstep stopped: the token watchdog or a deadlock (deterministic mode)".

- [ ] **Step 9: Run the tests and see them pass**

`build.ps1 -Preset win-x86-debug -NoTest`; `jsrf_tests.exe --test-case="*cri_*,*vblank_counter_read*,*replacement table*,*apply_game_patches*,*watchdog*,*sample_pc*,*deadline clock*,*--deterministic*,*game_patches.csv*"` → pass; then all of `jsrf_tests.exe`; `python tools/validate_symbols.py symbols` → `symbols OK`.

- [ ] **Step 10: Deterministic boots**

Unpaced, to the garage (fresh `--userdata`, cold cache: no hash yet, so that does not matter here):

```powershell
$exe = "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug\host\jsrf.exe"
$xbe = "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
$script = "C:\Users\jaylo\JSRF Decompilation\tests\integration\inputs\new_game.txt"
$u = Join-Path $env:TEMP ("jsrf_m4b_t6_" + [guid]::NewGuid())
$t0 = Get-Date
& $exe --xbe $xbe --userdata $u --hidden-window --deterministic --unpaced --run-for 75 --input-script $script --log "$env:TEMP\jsrf_m4b_t6_unpaced.log"; "exit=$LASTEXITCODE seconds=$(((Get-Date) - $t0).TotalSeconds)"
Select-String -Path "$env:TEMP\jsrf_m4b_t6_unpaced.log" -Pattern 'lockstep:|arena:|g_park|Stg00_|run-for elapsed|d3d: draws|TRAP|CRASH' | Select-Object -First 80
Remove-Item -Recurse -Force $u
```

Expected: `exit=0`; `lockstep: deterministic mode, unpaced`; no `lockstep: token held` and no `lockstep: deadlock`; the M4a stage marker (the g_park open, then the `Partition5` reads of `mssn0101.bin` and `Stg00_.bin`); `run-for elapsed`; no `TRAP` or `CRASH`. Note the host seconds and the number of frames (the last `d3d: draws` line comes every 600 frames) for Task 8. 75 virtual seconds must give at least 4000 frames; if not, note how many virtual seconds 4000 frames take.

Paced (`--deterministic` without `--unpaced`, `--input-script tests\integration\inputs\none.txt`, `--run-for 60`): expected `lockstep: deterministic mode, paced`, exit 0, and the `frame <n>: <fps> fps` lines after the title load read close to 59.94 (Task 8 checks it precisely).

If a run stops with `lockstep: token held ...` or `lockstep: deadlock ...`, that is risk M4b-R1 (another kernel-free spin) or a token bug. Look the EIP up in Ghidra (read-only) and report it to the controller with the log line, the decompiled loop and a proposed survey §9 row; do not add a glue site without that evidence and a spec amendment.

A normal-mode boot (Task 3 Step 9's command) still behaves as before: no `lockstep:` line at all.

- [ ] **Step 11: README, the spec, both presets, commit**

`README.md`: the options table gets

| `--deterministic` | Deterministic run (spec M4b): a virtual clock, one guest thread at a time, and the CRI glue that would spin replaced. The same XBE, data, warm `Z:` cache and input then run the game identically. Needs the guest arena at 0x10000000 (the log says `arena: 512 MB at 0x10000000`); otherwise the start is refused with exit code 1 | off |
| `--unpaced` | With `--deterministic`: virtual time runs as fast as the host computes it (tests); `--run-for` counts virtual seconds | paced to host time |

the exit codes table gets `| 4 | Deterministic run stopped: the run token was held for 10 s without progress (log line `lockstep: token held by thread <id> for 10 s at EIP <addr> [<symbol>]`), or no guest thread could run (`lockstep: deadlock ...`) |`, and a sentence: "In deterministic mode `--run-for` counts virtual seconds, and the log says `lockstep: deterministic mode, paced` (or `unpaced`)." In the M4b spec, M4b-D10: amendment A2's wording.

Both presets in full (x86 with `-Xbe`: `integration`, `integration_input` still pass).

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add symbols/game_patches.csv tools/validate_symbols.py host/symbols/symbol_db.h host/symbols/symbol_db.cpp host/lockstep/cri_glue.h host/lockstep/cri_glue.cpp host/lockstep/game_patches.h host/lockstep/game_patches.cpp host/lockstep/watchdog.h host/lockstep/watchdog.cpp host/cli.h host/cli.cpp host/boot.h host/boot.cpp host/render_loop.h host/render_loop.cpp host/CMakeLists.txt libs/xplat/include/xplat/xplat.h libs/xplat/CMakeLists.txt libs/xplat/src/win32/thread_sample.cpp libs/xplat/src/posix/thread_sample.cpp tests/host/test_cri_glue.cpp tests/host/test_game_patches.cpp tests/host/test_lockstep_watchdog.cpp tests/host/test_symbol_db.cpp tests/host/test_log_cli.cpp tests/host/test_render_loop.cpp tests/xplat/test_xplat.cpp tests/CMakeLists.txt README.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Deterministic mode in the host (M4b-D3, D6, D10): --deterministic and --unpaced, the four CRI glue replacements behind byte-checked patches, and the token watchdog" -m "A deterministic unpaced boot with new_game.txt reaches the GG's Garage: <host seconds> s for <frames> frames. Spec amendment A2 (the watchdog counts clock moves; pacing is not stuck)." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 7: Hashes, the hash log, poke, dump and `lockstep_diff.py`

Spec M4b-D8 (regions, per-frame hash in `Swap`), M4b-D9 (header, warm cache), M4b-D11 (`--poke`, `--dump-frame`), §4.3 (log format, comparer, `lockstep_diff.py`), §1 criteria 3 and 6; survey §8.4, §8.5, §9.4; rulings R7, R8, R9, R14, R15; amendments A4, A8, A9.

**Hash performance.** The `heap` region is every committed page of every NtAllocateVirtualMemory reservation (survey §8.5 has its size: tens of MB). Two things keep a frame's hash cheap: only committed pages are hashed (the arena's `committed_runs`, Task 3, never touches a reserved page), and the hasher is a word-at-a-time loop (ruling R7) in its own library, `jsrf_hasher`, compiled with `/O2` in every configuration exactly as `libs/xshader` is (its `CMakeLists.txt` explains why `/RTC1`, `/Od` and `/Ob0` are removed from that directory's Debug flags). Excluded ranges are handled per word, so the bulk of every region is hashed straight from guest memory without a copy.

**Files:**
- Create: `host/lockstep/hasher/CMakeLists.txt`, `host/lockstep/hasher/hasher.h`, `host/lockstep/hasher/hasher.cpp`, `host/lockstep/regions.h`, `host/lockstep/regions.cpp`, `host/lockstep/header.h`, `host/lockstep/header.cpp`, `host/lockstep/hash_log.h`, `host/lockstep/hash_log.cpp`, `host/lockstep/frame_dump.h`, `host/lockstep/frame_dump.cpp`, `host/lockstep/poke.h`, `host/lockstep/poke.cpp`, `host/lockstep/zcache.h`, `host/lockstep/zcache.cpp`, `host/lockstep/frame_lockstep.h`, `host/lockstep/frame_lockstep.cpp`, `tools/lockstep_diff.py`, `tools/test_lockstep_diff.py`
- Create (tests): `tests/host/test_lockstep_hash.cpp`, `tests/host/test_lockstep_log.cpp`, `tests/host/test_frame_lockstep.cpp`
- Modify: `host/CMakeLists.txt`, `host/cli.h`, `host/cli.cpp`, `host/boot.cpp`, `host/input/recording_input.h`, `host/input/recording_input.cpp`, `libs/xd3d8/include/xd3d8/xd3d8.h`, `libs/xd3d8/src/present.cpp`, `CMakeLists.txt` (root: the `lockstep_diff` ctest)
- Modify (tests): `tests/host/test_log_cli.cpp`, `tests/host/test_input_sources.cpp`, `tests/xd3d8/test_present.cpp`, `tests/CMakeLists.txt`
- Modify: `README.md`, `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (A8, A9)

**Interfaces:**
- Consumes: `Kernel::committed_virtual_memory()` (Task 3), `Kernel` in deterministic mode (Tasks 4–6), `xkrnl::XcSHAInit/Update/Final` (`xkrnl/functions.h`, 116-byte context), survey §8.4 (warm-cache marker), §9.4 (game object pointer, tick, exclusions).
- Produces:
  - `host/lockstep/hasher/hasher.h`: `struct ZeroedRange { size_t begin, end; };` `class Hasher { void add_word(uint64_t); void add_words(const uint8_t*, size_t); void add_words_zeroing(const uint8_t*, size_t, const ZeroedRange*, size_t); uint64_t finish() const; };`
  - `host/lockstep/regions.h`: the region constants, `GuestRun`, `GuestRange`, `Region`, `GuestBytes` (`std::function<const uint8_t*(uint32_t address, uint32_t size)>`), `read_guest_dword`, `frame_regions`, `hash_region`, `run_bytes`, `game_tick`.
  - `host/lockstep/header.h`: `kEpochText`, `struct LockstepHeader`, `format_header`, `parse_header`, `header_difference`, `sha1_hex`.
  - `host/lockstep/hash_log.h`: `RegionHash`, `FrameRecord`, `format_frame`, `HashLog`, `parse_hash_log`, `HashLogWriter`, `HashComparer`.
  - `host/lockstep/poke.h`: `struct Poke { uint32_t address, value; uint64_t frame; }`, `parse_poke`.
  - `host/lockstep/zcache.h`: `kWarmCacheMarker`, `bool zcache_warm(const std::filesystem::path& userdata)`.
  - `host/lockstep/frame_dump.h`: `bool write_frame_dump(const std::filesystem::path& dir, uint64_t frame, uint32_t tick, const std::vector<Region>&, const GuestBytes&, std::string& err)`.
  - `host/lockstep/frame_lockstep.h`: `LockstepOptions`, `LockstepEnv`, `class FrameLockstep { static std::unique_ptr<FrameLockstep> create(const LockstepOptions&, const LockstepHeader&, LockstepEnv, std::string& err); void on_frame(uint64_t frame); };`
  - `xd3d8::Services::frame_presented` (`void (*)(uint64_t frame)`, last member, default null).
  - `RecordingInput::create(inner, file, err, const std::string& preamble = {})`.
  - Options `--hash-log <file>`, `--hash-compare <file>`, `--poke <addr>=<dword>@<frame>` (repeatable), `--dump-frame <n>`, `--dump-dir <folder>`; exit code 3; ctest `lockstep_diff`.
  - Log lines: `lockstep: hash log <file>`; `lockstep: comparing with <file> (<n> frames)`; `lockstep: diverged at frame <n> (tick <t>) in <region>[, <region>...]`; `lockstep: reference ends at frame <n>; later frames are not compared`; `lockstep: poked 0x<addr> = 0x<value> at frame <n>`; `lockstep: frame <n> dumped to <folder>`; `lockstep: cold Z: cache, this run is not comparable` (Warn, deterministic mode only).

- [ ] **Step 1: Write the failing C++ tests**

Create `tests/host/test_lockstep_hash.cpp`:

```cpp
// The per-frame state hash (spec M4b-D8; plan ruling R7) and its regions (amendment A4). The reference values come
// from an independent Python model of ruling R7 (it is in the plan's Task 7, Step 1).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <vector>

#include "lockstep/hasher/hasher.h"
#include "lockstep/regions.h"

using namespace host::lockstep;

namespace {

// A fake guest: the game_globals range and one 64 KB heap block, as host buffers.
struct FakeGuest {
    static constexpr uint32_t kHeapBase = 0x12000000;
    std::vector<uint8_t> globals = std::vector<uint8_t>(kGameGlobalsEnd - kGameGlobalsBegin);
    std::vector<uint8_t> heap = std::vector<uint8_t>(0x10000);
    uint8_t* at(uint32_t address, uint32_t size) {
        if (address >= kGameGlobalsBegin && address + size <= kGameGlobalsEnd) return &globals[address - kGameGlobalsBegin];
        if (address >= kHeapBase && address + size <= kHeapBase + heap.size()) return &heap[address - kHeapBase];
        return nullptr;
    }
    GuestBytes bytes() {
        return [this](uint32_t address, uint32_t size) -> const uint8_t* { return at(address, size); };
    }
    void put32(uint32_t address, uint32_t value) { std::memcpy(at(address, 4), &value, 4); }
};

}  // namespace

TEST_CASE("the hasher matches the reference model (plan ruling R7)") {
    CHECK(Hasher{}.finish() == 0x9ca066f1a4ab2eeaull);
    Hasher one;
    one.add_word(1);
    CHECK(one.finish() == 0x1251d38ba4675c68ull);
    uint8_t counting[16];
    for (int i = 0; i < 16; ++i) counting[i] = uint8_t(i);
    Hasher h;
    h.add_words(counting, 16);
    CHECK(h.finish() == 0xdc80c6cc184713f9ull);
    const uint8_t zeros[8] = {};
    Hasher z;
    z.add_words(zeros, 8);
    CHECK(z.finish() == 0x0b4088db6c88ae9eull);
}

TEST_CASE("zeroed ranges hash as zero bytes, wherever they fall in a word") {
    std::vector<uint8_t> data(64);
    for (size_t i = 0; i < data.size(); ++i) data[i] = uint8_t(0x11 + i);
    const ZeroedRange ranges[] = {{4, 12}, {20, 24}, {60, 64}};
    std::vector<uint8_t> copy = data;
    for (const ZeroedRange& r : ranges) std::fill(copy.begin() + ptrdiff_t(r.begin), copy.begin() + ptrdiff_t(r.end), uint8_t(0));
    Hasher zeroing;
    zeroing.add_words_zeroing(data.data(), data.size(), ranges, 3);
    Hasher plain;
    plain.add_words(copy.data(), copy.size());
    CHECK(zeroing.finish() == plain.finish());
    Hasher unmasked;
    unmasked.add_words(data.data(), data.size());
    CHECK(unmasked.finish() != zeroing.finish());
    data[5] = 0xEE;   // inside a zeroed range: no effect
    Hasher again;
    again.add_words_zeroing(data.data(), data.size(), ranges, 3);
    CHECK(again.finish() == zeroing.finish());
}

TEST_CASE("a size that is not a multiple of 8 ends in a zero-padded word (the widened game_globals is 0x92914 bytes)") {
    std::vector<uint8_t> twelve(12, 0x5A);
    std::vector<uint8_t> sixteen = twelve;
    sixteen.resize(16, 0);
    Hasher a;
    a.add_words(twelve.data(), twelve.size());
    Hasher b;
    b.add_words(sixteen.data(), sixteen.size());
    CHECK(a.finish() == b.finish());
    const ZeroedRange last[] = {{8, 12}};
    Hasher c;
    c.add_words_zeroing(twelve.data(), twelve.size(), last, 1);
    std::vector<uint8_t> cleared = sixteen;
    std::fill(cleared.begin() + 8, cleared.end(), uint8_t(0));
    Hasher d;
    d.add_words(cleared.data(), cleared.size());
    CHECK(c.finish() == d.finish());
}

TEST_CASE("a region hashes each run's address and size, then its bytes (plan ruling R7)") {
    std::vector<uint8_t> buffer(16);
    for (int i = 0; i < 16; ++i) buffer[size_t(i)] = uint8_t(i);
    std::vector<uint8_t> ones(8, 0xFF);
    const GuestBytes memory = [&](uint32_t address, uint32_t) -> const uint8_t* {
        if (address == 0x10000000) return buffer.data();
        if (address == 0x10010000) return ones.data();
        return nullptr;
    };
    Region r{"test", {{0x10000000, 16}}, {}};
    CHECK(hash_region(r, memory) == 0x9fe39f547736aadcull);
    r.zeroed = {{0x10000004, 0x10000008}};
    CHECK(hash_region(r, memory) == 0x2a724d7d10cce951ull);
    r.zeroed.clear();
    r.runs.push_back({0x10010000, 8});
    CHECK(hash_region(r, memory) == 0xed64ce9551a23b41ull);
    CHECK(hash_region(Region{"empty", {}, {}}, memory) == 0x9ca066f1a4ab2eeaull);   // ruling R9: no game object yet
}

TEST_CASE("the frame regions follow spec M4b-D8 and amendment A4") {
    FakeGuest g;
    const std::vector<xkrnl::MemoryRun> heap = {{FakeGuest::kHeapBase, 0x10000}};
    std::vector<Region> regions = frame_regions(g.bytes(), heap);
    REQUIRE(regions.size() == 3);
    CHECK(regions[0].name == "game_globals");
    REQUIRE(regions[0].runs.size() == 1);
    CHECK(regions[0].runs[0].address == 0x001EB760);
    CHECK(regions[0].runs[0].size == 0x70000);
    REQUIRE(regions[0].zeroed.size() == 1);
    CHECK(regions[0].zeroed[0].begin == 0x00251D40);
    CHECK(regions[0].zeroed[0].end == 0x00251D44);
    CHECK(regions[1].name == "game_object");
    CHECK(regions[1].runs.empty());   // *(0x22FCE0) is still 0 (ruling R9)
    CHECK(game_tick(g.bytes()) == 0);
    CHECK(regions[2].name == "heap");
    REQUIRE(regions[2].runs.size() == 1);
    CHECK(regions[2].runs[0].address == FakeGuest::kHeapBase);

    const uint32_t game = FakeGuest::kHeapBase + 0x100;
    g.put32(kGameObjectPointer, game);
    g.put32(game + kGameTickOffset, 77);
    regions = frame_regions(g.bytes(), heap);
    REQUIRE(regions[1].runs.size() == 1);
    CHECK(regions[1].runs[0].address == game);
    CHECK(regions[1].runs[0].size == 0x8840);
    REQUIRE(regions[1].zeroed.size() == 2);
    CHECK(regions[1].zeroed[0].begin == game + 0x7C);
    CHECK(regions[1].zeroed[0].end == game + 0x88);
    CHECK(regions[1].zeroed[1].begin == game + 0x87B8);
    CHECK(regions[1].zeroed[1].end == game + 0x87C8);
    CHECK(game_tick(g.bytes()) == 77);

    // An excluded dword changes nothing; any other dword changes the hash.
    const uint64_t before = hash_region(regions[0], g.bytes());
    g.put32(kDebugObjectCount, 123);
    CHECK(hash_region(regions[0], g.bytes()) == before);
    g.put32(0x0022E58C, 0x12345678);   // RNG1's seed (survey §4.1)
    CHECK(hash_region(regions[0], g.bytes()) != before);
    const uint64_t game_before = hash_region(regions[1], g.bytes());
    const uint64_t heap_before = hash_region(regions[2], g.bytes());
    REQUIRE(regions[2].zeroed.size() == 2);   // the game object's exclusions apply to the heap too (pre-flight P3)
    g.put32(game + 0x80, 60);           // Tps: profiling
    g.put32(game + 0x87C0, 999);        // Draw: profiling
    CHECK(hash_region(regions[1], g.bytes()) == game_before);
    CHECK(hash_region(regions[2], g.bytes()) == heap_before);
    const std::vector<uint8_t> heap_dump = run_bytes(regions[2], regions[2].runs[0], g.bytes());
    uint32_t heap_tps = 1;
    std::memcpy(&heap_tps, &heap_dump[0x100 + 0x80], 4);   // the game object starts 0x100 into the heap block
    CHECK(heap_tps == 0);
    g.put32(game + 0x94, 1);            // the pacing mode: game state
    CHECK(hash_region(regions[1], g.bytes()) != game_before);
    // run_bytes is what the dump writes: the zeroed ranges come out as zeros.
    const std::vector<uint8_t> dumped = run_bytes(regions[1], regions[1].runs[0], g.bytes());
    REQUIRE(dumped.size() == 0x8840);
    uint32_t tps = 1;
    std::memcpy(&tps, &dumped[0x80], 4);
    CHECK(tps == 0);
    uint32_t mode = 0;
    std::memcpy(&mode, &dumped[0x94], 4);
    CHECK(mode == 1);
}
```

Create `tests/host/test_lockstep_log.cpp`:

```cpp
// The lockstep header, the hash log, the comparer, --poke and the warm-cache check (spec M4b-D9, D11, §4.3; amendments
// A8, A9; plan rulings R14, R15).
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "lockstep/hash_log.h"
#include "lockstep/header.h"
#include "lockstep/poke.h"
#include "lockstep/zcache.h"

using namespace host::lockstep;

namespace {

LockstepHeader sample_header() {
    LockstepHeader h;
    h.xbe_sha1 = "0123456789abcdef0123456789abcdef01234567";
    h.arena_base = 0x10000000;
    h.deterministic = true;
    h.zcache_warm = true;
    return h;
}

FrameRecord frame(uint64_t n, uint32_t tick, uint64_t globals, uint64_t object, uint64_t heap) {
    return FrameRecord{n, tick, {{"game_globals", globals}, {"game_object", object}, {"heap", heap}}};
}

}  // namespace

TEST_CASE("the header has spec §4.3's two lines and reads back (spec M4b-D9)") {
    const std::string text = format_header(sample_header());
    CHECK(text == "# jsrf-lockstep 1\n# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode "
                  "deterministic epoch 2001-11-15T00:00:00Z zcache warm\n");
    std::string err;
    const std::optional<LockstepHeader> back =
        parse_header("# jsrf-lockstep 1",
                     "# xbe-sha1 0123456789abcdef0123456789abcdef01234567 arena 0x10000000 mode deterministic "
                     "epoch 2001-11-15T00:00:00Z zcache warm",
                     err);
    REQUIRE_MESSAGE(back, err);
    CHECK_FALSE(header_difference(sample_header(), *back).has_value());
    CHECK_FALSE(parse_header("# jsrf-lockstep 2", "# xbe-sha1 x", err));
    CHECK(err == "line 1: expected '# jsrf-lockstep 1'");
}

TEST_CASE("header_difference names the first field that differs") {
    LockstepHeader run = sample_header();
    run.zcache_warm = false;
    CHECK(header_difference(sample_header(), run) == std::optional<std::string>("zcache: reference warm, this run cold"));
    run = sample_header();
    run.arena_base = 0x20000000;
    CHECK(header_difference(sample_header(), run) ==
          std::optional<std::string>("arena: reference 0x10000000, this run 0x20000000"));
    run = sample_header();
    run.deterministic = false;
    CHECK(header_difference(sample_header(), run) ==
          std::optional<std::string>("mode: reference deterministic, this run normal"));
}

TEST_CASE("sha1_hex is SHA-1 in lower-case hex") {
    const std::string abc = "abc";
    CHECK(sha1_hex(std::vector<uint8_t>(abc.begin(), abc.end())) == "a9993e364706816aba3e25717850c26c9cd0d89d");
}

TEST_CASE("frame lines read back, and an incomplete last line is ignored (plan ruling R15)") {
    const std::string line = format_frame(frame(1, 0, 0x0123456789abcdefull, 0x9ca066f1a4ab2eeaull, 2));
    CHECK(line == "frame 1 tick 0 game_globals=0123456789abcdef game_object=9ca066f1a4ab2eea heap=0000000000000002\n");
    const std::string text = format_header(sample_header()) + line + format_frame(frame(2, 1, 3, 4, 5)) + "frame 3 ti";
    std::string err;
    const std::optional<HashLog> log = parse_hash_log(text, err);
    REQUIRE_MESSAGE(log, err);
    REQUIRE(log->frames.size() == 2);
    CHECK(log->frames[1].frame == 2);
    CHECK(log->frames[1].tick == 1);
    CHECK(log->frames[1].hashes[2].region == "heap");
    CHECK(log->frames[1].hashes[2].hash == 5);
    CHECK_FALSE(parse_hash_log(format_header(sample_header()) + "frame x\n" + line, err));
    CHECK(err.rfind("line 3: ", 0) == 0);
}

TEST_CASE("the comparer reports the first differing frame with every differing region (spec §4.3)") {
    HashComparer comparer({frame(1, 0, 1, 2, 3), frame(2, 1, 1, 2, 3), frame(3, 2, 1, 2, 3)});
    CHECK_FALSE(comparer.check(frame(1, 0, 1, 2, 3)).divergence);
    const HashComparer::Verdict v = comparer.check(frame(2, 1, 9, 2, 8));
    CHECK(v.divergence == std::optional<std::string>("lockstep: diverged at frame 2 (tick 1) in game_globals, heap"));
}

TEST_CASE("past the reference's last frame nothing is compared, and that is said once (amendment A8)") {
    HashComparer comparer({frame(1, 0, 1, 2, 3)});
    HashComparer::Verdict v = comparer.check(frame(2, 1, 7, 7, 7));
    CHECK_FALSE(v.divergence);
    CHECK(v.note == std::optional<std::string>("lockstep: reference ends at frame 1; later frames are not compared"));
    v = comparer.check(frame(3, 2, 7, 7, 7));
    CHECK_FALSE(v.divergence);
    CHECK_FALSE(v.note);
}

TEST_CASE("parse_poke reads <addr>=<dword>@<frame> and refuses what cannot be poked (spec M4b-D11)") {
    std::string err;
    const std::optional<Poke> p = parse_poke("0x0022E58C=0x12345678@3000", err);
    REQUIRE_MESSAGE(p, err);
    CHECK(p->address == 0x0022E58C);
    CHECK(p->value == 0x12345678);
    CHECK(p->frame == 3000);
    CHECK_FALSE(parse_poke("0x0022E58D=0x1@5", err));    // not 4-byte aligned
    CHECK(err == "--poke: the address must be 4-byte aligned and inside the mapped XBE (0x00011000-0x00289000)");
    CHECK_FALSE(parse_poke("0x10000000=0x1@5", err));    // the arena, not the XBE
    CHECK_FALSE(parse_poke("0x0022E58C=1@5", err));      // values are hex with 0x
    CHECK(err == "--poke needs <address>=<dword>@<frame>, for example 0x0022E58C=0x12345678@3000");
    CHECK_FALSE(parse_poke("0x0022E58C=0x1@0", err));    // frames count from 1
}

TEST_CASE("the Z: cache is warm when a cache partition holds the marker and no copy is half done (plan ruling R14)") {
    const std::filesystem::path u = std::filesystem::temp_directory_path() / "jsrf_test_zcache";
    std::filesystem::remove_all(u);
    std::filesystem::create_directories(u / "cache" / "5");
    CHECK_FALSE(zcache_warm(u));
    const std::filesystem::path marker = u / "cache" / "5" / std::filesystem::path(kWarmCacheMarker);
    std::filesystem::create_directories(marker.parent_path());
    std::ofstream(marker) << "x";
    CHECK(zcache_warm(u));
    std::ofstream(u / "cache" / "5" / "Media" / "half.bin~") << "x";   // a copy in progress
    CHECK_FALSE(zcache_warm(u));
    std::filesystem::remove_all(u);
}
```

Create `tests/host/test_frame_lockstep.cpp`:

```cpp
// The frame hook (spec M4b-D8, D11; plan ruling R8) over a fake guest: hash log, comparison, poke and dump.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "lockstep/frame_lockstep.h"

using namespace host::lockstep;

namespace {

struct FakeGuest {
    std::vector<uint8_t> globals = std::vector<uint8_t>(kGameGlobalsEnd - kGameGlobalsBegin);
    std::vector<std::string> lines;
    unsigned stopped_with = 0;
    std::string stop_line;
    uint8_t* at(uint32_t address) { return &globals[address - kGameGlobalsBegin]; }
    LockstepEnv env() {
        LockstepEnv e;
        e.bytes = [this](uint32_t address, uint32_t size) -> const uint8_t* {
            return address >= kGameGlobalsBegin && address + size <= kGameGlobalsEnd ? at(address) : nullptr;
        };
        e.writable_dword = [this](uint32_t address) { return reinterpret_cast<uint32_t*>(at(address)); };
        e.heap_runs = [] { return std::vector<xkrnl::MemoryRun>{}; };
        e.log = [this](const std::string& line) { lines.push_back(line); };
        e.stop = [this](unsigned code, const std::string& line) {
            stopped_with = code;
            stop_line = line;
        };
        return e;
    }
};

std::string read_text(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

LockstepHeader header() {
    LockstepHeader h;
    h.xbe_sha1 = std::string(40, 'a');
    h.arena_base = 0x10000000;
    h.deterministic = true;
    h.zcache_warm = true;
    return h;
}

}  // namespace

TEST_CASE("a run compared with its own hash log agrees, and a poke is caught at its frame, region and tick") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_frame_lockstep";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "dump");
    std::string err;

    // The reference run: three frames.
    FakeGuest a;
    LockstepOptions write_options;
    write_options.hash_log = dir / "reference.txt";
    std::unique_ptr<FrameLockstep> writer = FrameLockstep::create(write_options, header(), a.env(), err);
    REQUIRE_MESSAGE(writer, err);
    for (uint64_t n = 1; n <= 3; ++n) writer->on_frame(n);
    writer.reset();
    const std::string reference = read_text(dir / "reference.txt");
    CHECK(reference.rfind("# jsrf-lockstep 1\n# xbe-sha1 ", 0) == 0);
    CHECK(reference.find("\nframe 3 tick 0 game_globals=") != std::string::npos);

    // The same memory agrees with it.
    FakeGuest b;
    LockstepOptions compare_options;
    compare_options.hash_compare = dir / "reference.txt";
    std::unique_ptr<FrameLockstep> same = FrameLockstep::create(compare_options, header(), b.env(), err);
    REQUIRE_MESSAGE(same, err);
    for (uint64_t n = 1; n <= 3; ++n) same->on_frame(n);
    CHECK(b.stopped_with == 0);

    // A poke at frame 2, dumped there too: the run stops at frame 2 in game_globals, after writing the dump.
    FakeGuest c;
    LockstepOptions poke_options = compare_options;
    poke_options.pokes = {Poke{0x0022E58C, 0x12345678, 2}};
    poke_options.dump_frame = 2;
    poke_options.dump_dir = dir / "dump";
    std::unique_ptr<FrameLockstep> poked = FrameLockstep::create(poke_options, header(), c.env(), err);
    REQUIRE_MESSAGE(poked, err);
    poked->on_frame(1);
    CHECK(c.stopped_with == 0);
    poked->on_frame(2);
    CHECK(c.stopped_with == 3);
    CHECK(c.stop_line == "lockstep: diverged at frame 2 (tick 0) in game_globals");
    CHECK(std::find(c.lines.begin(), c.lines.end(), "lockstep: poked 0x0022E58C = 0x12345678 at frame 2") != c.lines.end());
    // The dump holds the poked dword at its offset in game_globals.bin, and map.txt names the run.
    const std::string globals = read_text(dir / "dump" / "game_globals.bin");
    REQUIRE(globals.size() == kGameGlobalsEnd - kGameGlobalsBegin);
    uint32_t poked_value = 0;
    std::memcpy(&poked_value, globals.data() + (0x0022E58C - kGameGlobalsBegin), 4);
    CHECK(poked_value == 0x12345678);
    const std::string map = read_text(dir / "dump" / "map.txt");
    // Built from the constants (pre-flight P4), so Task 8's widening of kGameGlobalsEnd does not break it.
    char globals_line[96];
    std::snprintf(globals_line, sizeof globals_line, "game_globals 0x00000000 0x%08X 0x%08X\n", kGameGlobalsBegin,
                  kGameGlobalsEnd - kGameGlobalsBegin);
    CHECK(map == std::string("# jsrf-lockstep-dump 1\n# frame 2 tick 0\n") + globals_line);
    CHECK(std::filesystem::file_size(dir / "dump" / "heap.bin") == 0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("a reference with a different header is refused before the run starts (spec M4b-D9)") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_frame_lockstep_header";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    LockstepHeader cold = header();
    cold.zcache_warm = false;
    std::ofstream(dir / "reference.txt", std::ios::binary) << format_header(cold);
    FakeGuest g;
    LockstepOptions options;
    options.hash_compare = dir / "reference.txt";
    std::string err;
    CHECK(FrameLockstep::create(options, header(), g.env(), err) == nullptr);
    CHECK(err == "--hash-compare " + (dir / "reference.txt").string() + ": zcache: reference cold, this run warm");
    std::filesystem::remove_all(dir);
}
```

Append to `tests/xd3d8/test_present.cpp`:

```cpp
namespace {
std::vector<uint64_t> g_presented;
void record_presented(uint64_t frame) {
    g_presented.push_back(frame);
}
}  // namespace

TEST_CASE("Swap reports each presented frame to the frame_presented hook (spec M4b-D8)") {
    D3dFixture f;
    xd3d8::set_services(xd3d8::Services{&f.frames, f.d3d_globals.data(), f.d3d_tables.data(), &record_presented});
    g_presented.clear();
    create_jsrf_device();
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    CHECK(g_presented == std::vector<uint64_t>{1, 2});
}
```

Append to `tests/host/test_input_sources.cpp`:

```cpp
TEST_CASE("a recording starts with the lockstep header when given one, and still parses as a script (amendment A9)") {
    FakeInner inner;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / "jsrf_test_recording_preamble.txt";
    std::string err;
    std::unique_ptr<host::input::RecordingInput> recorder =
        host::input::RecordingInput::create(inner, file, err, "# jsrf-lockstep 1\n# xbe-sha1 x\n");
    REQUIRE_MESSAGE(recorder, err);
    recorder->state(0, 0);
    recorder.reset();
    const std::string text = read_file_text(file);
    CHECK(text.rfind("# jsrf-lockstep 1\n# xbe-sha1 x\n" + std::string(host::input::kScriptHeader) + "\n", 0) == 0);
    std::optional<Script> script = host::input::parse_script(text, err);
    CHECK_MESSAGE(script, err);
    std::filesystem::remove(file);
}
```

Append to `tests/host/test_log_cli.cpp`:

```cpp
TEST_CASE("parse_cli reads the lockstep options and their rules (spec M4b-D11, amendment A8)") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_cli_lockstep";
    std::filesystem::create_directories(dir);
    std::ofstream(dir / "reference.txt") << "x";
    const std::string log = (dir / "h.txt").string(), reference = (dir / "reference.txt").string(), folder = dir.string();
    std::string err;
    {
        std::vector<std::string> args = {"jsrf", "--xbe", "default.xbe", "--deterministic", "--hash-log", log,
                                         "--hash-compare", reference, "--poke", "0x0022E58C=0x12345678@3000",
                                         "--dump-frame", "3000", "--dump-dir", folder};
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        auto o = host::parse_cli(int(argv.size()), argv.data(), exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->hash_log == log);
        CHECK(o->hash_compare == reference);
        REQUIRE(o->pokes.size() == 1);
        CHECK(o->pokes[0].frame == 3000);
        CHECK(o->dump_frame == std::optional<uint64_t>(3000));
        CHECK(o->dump_dir == folder);
    }
    const auto refused = [&](std::vector<std::string> args, const std::string& message) {
        std::vector<char*> argv;
        for (std::string& a : args) argv.push_back(a.data());
        CHECK_FALSE(host::parse_cli(int(argv.size()), argv.data(), exe, err));
        CHECK(err == message);
    };
    refused({"jsrf", "--xbe", "d.xbe", "--poke", "0x0022E58C=0x1@5"}, "--poke needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--dump-frame", "5"}, "--dump-frame and --dump-dir go together");
    refused({"jsrf", "--xbe", "d.xbe", "--dump-frame", "5", "--dump-dir", folder}, "--dump-frame needs --deterministic");
    refused({"jsrf", "--xbe", "d.xbe", "--hash-compare", (dir / "missing.txt").string()},
            "--hash-compare: file does not exist");
    refused({"jsrf", "--xbe", "d.xbe", "--hash-log", reference, "--hash-compare", reference},
            "--hash-log must name a different file than --hash-compare");
    refused({"jsrf", "--xbe", "d.xbe", "--deterministic", "--poke", "0x0022E58C=1@5"},
            "--poke needs <address>=<dword>@<frame>, for example 0x0022E58C=0x12345678@3000");
    // --hash-log alone works in normal mode (amendment A8).
    std::vector<std::string> normal = {"jsrf", "--xbe", "d.xbe", "--hash-log", log};
    std::vector<char*> argv;
    for (std::string& a : normal) argv.push_back(a.data());
    CHECK(host::parse_cli(int(argv.size()), argv.data(), exe, err));
    std::filesystem::remove_all(dir);
}
```

Add `host/test_lockstep_hash.cpp host/test_lockstep_log.cpp host/test_frame_lockstep.cpp` to the `JSRF_BUILD_HOST` unit-test sources in `tests/CMakeLists.txt`.

- [ ] **Step 2: Write the failing Python test**

The reference values above came from this model of ruling R7 (kept here, not committed, so a reviewer can re-derive them):

```python
M = (1 << 64) - 1
SEED, K1, K2 = 0x9E3779B97F4A7C15, 0x87C37B91114253D5, 0x4CF5AD432745937F
rotl = lambda x, r: ((x << r) | (x >> (64 - r))) & M
def fmix(h):
    h ^= h >> 33; h = (h * 0xFF51AFD7ED558CCD) & M; h ^= h >> 33; h = (h * 0xC4CEB9FE1A85EC53) & M; return h ^ (h >> 33)
def hash_words(words):
    h = SEED
    for w in words: h = (rotl(h ^ ((w * K1) & M), 31) * K2) & M
    return fmix(h ^ ((len(words) * 8) & M))
```

Create `tools/test_lockstep_diff.py`:

```python
"""Unit tests for tools/lockstep_diff.py (spec M4b section 1 criterion 6). Run: python tools/test_lockstep_diff.py"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import lockstep_diff  # noqa: E402


def write_dump(folder, regions):
    """regions: {name: [(address, bytes), ...]}; writes <name>.bin and map.txt the way jsrf.exe --dump-frame does."""
    lines = ["# jsrf-lockstep-dump 1", "# frame 3 tick 7"]
    for name in lockstep_diff.REGIONS:
        data = b""
        for address, content in regions.get(name, []):
            lines.append(f"{name} 0x{len(data):08X} 0x{address:08X} 0x{len(content):08X}")
            data += content
        (folder / f"{name}.bin").write_bytes(data)
    (folder / "map.txt").write_text("\n".join(lines) + "\n", encoding="utf-8")


class LockstepDiffTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.a = self.root / "a"
        self.b = self.root / "b"
        self.a.mkdir()
        self.b.mkdir()

    def tearDown(self):
        self.tmp.cleanup()

    def run_main(self, *args):
        return lockstep_diff.main(["lockstep_diff.py", *[str(a) for a in args]])

    def test_equal_dumps(self):
        regions = {"game_globals": [(0x001EB760, bytes(range(16)))], "heap": [(0x12000000, b"\x01" * 8)]}
        write_dump(self.a, regions)
        write_dump(self.b, regions)
        self.assertIsNone(lockstep_diff.first_difference(self.a, self.b))
        self.assertEqual(self.run_main(self.a, self.b), 0)

    def test_first_difference_names_address_region_offset_and_values(self):
        changed = bytearray(16)
        changed[8:12] = (0x12345678).to_bytes(4, "little")
        write_dump(self.a, {"heap": [(0x12000000, bytes(8)), (0x12010000, bytes(16))]})
        write_dump(self.b, {"heap": [(0x12000000, bytes(8)), (0x12010000, bytes(changed))]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "first difference at 0x12010008 (heap +0x10): 0x00000000 vs 0x12345678")
        self.assertEqual(self.run_main(self.a, self.b), 1)

    def test_an_earlier_region_is_reported_first(self):
        write_dump(self.a, {"game_globals": [(0x001EB760, bytes(8))], "heap": [(0x12000000, bytes(8))]})
        write_dump(self.b, {"game_globals": [(0x001EB760, bytes(4) + b"\xff" * 4)], "heap": [(0x12000000, b"\x01" * 8)]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "first difference at 0x001EB764 (game_globals +0x4): 0x00000000 vs 0xFFFFFFFF")

    def test_a_different_layout_is_reported(self):
        write_dump(self.a, {"heap": [(0x12000000, bytes(8))]})
        write_dump(self.b, {"heap": [(0x12010000, bytes(8))]})
        self.assertEqual(lockstep_diff.first_difference(self.a, self.b),
                         "layout differs in heap: 0x12000000+0x8 vs 0x12010000+0x8")
        self.assertEqual(self.run_main(self.a, self.b), 1)

    def test_usage_and_missing_files(self):
        self.assertEqual(lockstep_diff.main(["lockstep_diff.py"]), 2)
        self.assertEqual(self.run_main(self.a, self.root / "missing"), 2)


if __name__ == "__main__":
    unittest.main()
```

In the root `CMakeLists.txt`, after the `validate_symbols` test:

```cmake
# tools/lockstep_diff.py (spec M4b §4.3): its unit tests, like the symbols validator a Python ctest.
add_test(NAME lockstep_diff COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/test_lockstep_diff.py)
```

- [ ] **Step 3: Run the builds and the Python test to see them fail**

`build.ps1 -Preset win-x86-debug -NoTest` → compile errors (the new headers do not exist). `python tools/test_lockstep_diff.py` → `ModuleNotFoundError: No module named 'lockstep_diff'`.

- [ ] **Step 4: The hasher library**

Create `host/lockstep/hasher/CMakeLists.txt`:

```cmake
# The per-frame state hash (spec M4b-D8, plan ruling R7). A deterministic run hashes tens of MB every frame, so this
# library is optimised in every configuration, Debug included, the same way as libs/xshader: MSVC's Debug flags
# "/Ob0 /Od /RTC1" are removed in this directory only (CMAKE_CXX_FLAGS_DEBUG is per directory; /O2 cannot be combined
# with /RTC1, error D8016, and /O2 after /Od draws the D9025 warning), and /O2 is added for Debug.
string(REGEX REPLACE "/RTC[1csu]*" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Od" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")
string(REPLACE "/Ob0" "" CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG}")

add_library(jsrf_hasher STATIC hasher.cpp)
target_compile_features(jsrf_hasher PUBLIC cxx_std_20)
target_compile_options(jsrf_hasher PRIVATE $<$<CONFIG:Debug>:/O2>)
```

Create `host/lockstep/hasher/hasher.h`:

```cpp
#pragma once
// The 64-bit hash of the per-frame game state (spec M4b-D8; plan ruling R7). Fed 8 bytes at a time:
//   state starts at 0x9E3779B97F4A7C15;
//   each little-endian word w: state = rotl64(state ^ (w * 0x87C37B91114253D5), 31) * 0x4CF5AD432745937F;
//   finish: state ^ (8 * the number of words), then MurmurHash3's fmix64. A last partial word is zero-padded.
// The two multipliers are MurmurHash3 x64's c1 and c2. Built optimised in every configuration (CMakeLists.txt).
#include <cstddef>
#include <cstdint>

namespace host::lockstep {

// Bytes [begin, end) of the data being hashed that count as zero (spec M4b-D8's exclusions, amendment A4).
struct ZeroedRange {
    size_t begin = 0;
    size_t end = 0;
};

class Hasher {
public:
    void add_word(uint64_t word);
    // `data` needs no alignment. A last partial word (size not a multiple of 8) is zero-padded: the widened
    // game_globals region (0x1EB760-0x27E074, Task 8) is 0x92914 bytes.
    void add_words(const uint8_t* data, size_t size);
    // add_words, with every byte inside one of `zeroed` (sorted, not overlapping) read as 0.
    void add_words_zeroing(const uint8_t* data, size_t size, const ZeroedRange* zeroed, size_t zeroed_count);
    uint64_t finish() const;

private:
    uint64_t state_ = 0x9E3779B97F4A7C15ull;
    uint64_t words_ = 0;
};

}  // namespace host::lockstep
```

Create `host/lockstep/hasher/hasher.cpp`:

```cpp
#include "hasher.h"

#include <algorithm>
#include <cstring>

namespace host::lockstep {
namespace {

constexpr uint64_t kWordMultiplier = 0x87C37B91114253D5ull;    // MurmurHash3 x64 c1
constexpr uint64_t kRoundMultiplier = 0x4CF5AD432745937Full;   // MurmurHash3 x64 c2

uint64_t rotate_left(uint64_t x, int bits) {
    return (x << bits) | (x >> (64 - bits));
}

bool zeroed_byte(size_t offset, const ZeroedRange* zeroed, size_t zeroed_count) {
    for (size_t i = 0; i < zeroed_count; ++i) {
        if (offset >= zeroed[i].begin && offset < zeroed[i].end) return true;
    }
    return false;
}

}  // namespace

void Hasher::add_word(uint64_t word) {
    state_ = rotate_left(state_ ^ (word * kWordMultiplier), 31) * kRoundMultiplier;
    ++words_;
}

void Hasher::add_words(const uint8_t* data, size_t size) {
    size_t i = 0;
    for (; i + 8 <= size; i += 8) {
        uint64_t word;
        std::memcpy(&word, data + i, 8);   // unaligned-safe; the compiler turns it into one load
        add_word(word);
    }
    if (i < size) {
        uint64_t word = 0;   // a last partial word, zero-padded
        std::memcpy(&word, data + i, size - i);
        add_word(word);
    }
}

void Hasher::add_words_zeroing(const uint8_t* data, size_t size, const ZeroedRange* zeroed, size_t zeroed_count) {
    size_t done = 0;   // bytes of `data` hashed so far, always a multiple of 8
    for (size_t r = 0; r < zeroed_count; ++r) {
        // The words before the range at full speed; then the words the range touches one at a time. A word two
        // ranges share is done once (by the first), and zeroed_byte checks every range.
        const size_t first_word = zeroed[r].begin / 8 * 8;
        if (first_word > done) {
            add_words(data + done, first_word - done);
            done = first_word;
        }
        const size_t end_word = std::min(size, (zeroed[r].end + 7) / 8 * 8);
        for (; done < end_word; done += 8) {
            uint8_t bytes[8] = {};
            std::memcpy(bytes, data + done, std::min<size_t>(8, size - done));   // the last word may be partial
            for (size_t i = 0; i < 8; ++i) {
                if (zeroed_byte(done + i, zeroed, zeroed_count)) bytes[i] = 0;
            }
            uint64_t word;
            std::memcpy(&word, bytes, 8);
            add_word(word);
        }
    }
    if (size > done) add_words(data + done, size - done);
}

uint64_t Hasher::finish() const {
    uint64_t h = state_ ^ (words_ * 8);
    // MurmurHash3's fmix64: every input bit reaches every output bit.
    h ^= h >> 33;
    h *= 0xFF51AFD7ED558CCDull;
    h ^= h >> 33;
    h *= 0xC4CEB9FE1A85EC53ull;
    h ^= h >> 33;
    return h;
}

}  // namespace host::lockstep
```

In `host/CMakeLists.txt`: `add_subdirectory(lockstep/hasher)` (before `jsrf_host_core` links it) and `target_link_libraries(jsrf_host_core PUBLIC jsrf_hasher)`; the host folder is already `jsrf_host_core`'s public include directory, so `#include "lockstep/hasher/hasher.h"` works everywhere.

- [ ] **Step 5: Regions, header, hash log, poke, warm cache, dump**

Create `host/lockstep/regions.h`:

```cpp
#pragma once
// The game state hashed every frame (spec M4b-D8, amendment A4; survey §9.4), as three regions of guest memory:
//   game_globals  0x001EB760-0x0025B760, the game's .data/.bss below the CRI/D3D/DSOUND globals, minus the debug
//                 object count 0x00251D40;
//   game_object   the 0x8840 bytes at *(0x0022FCE0), minus the profiling dwords +0x7C..+0x87 and +0x87B8..+0x87C7;
//   heap          every committed, readable page of every NtAllocateVirtualMemory reservation, in address order,
//                 minus the game object's profiling dwords (the game object lives in the heap; pre-flight P3).
// Excluded bytes are hashed as zeros. Never hashed: the low pool (host pointers), Mm* memory (D3D and DSOUND
// resources), stacks, and the globals above 0x0025B760.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace host::lockstep {

constexpr uint32_t kGameGlobalsBegin = 0x001EB760;
constexpr uint32_t kGameGlobalsEnd = 0x0025B760;      // Task 8 tries 0x0027E074 (spec M4b-D8's widening)
constexpr uint32_t kDebugObjectCount = 0x00251D40;    // "Object=%d", zeroed by the debug overlay of 0x00013A80
constexpr uint32_t kGameObjectPointer = 0x0022FCE0;   // the main loop's game object (0x00013F80 passes it to 0x00013A80)
constexpr uint32_t kGameObjectSize = 0x8840;
constexpr uint32_t kGameTickOffset = 0x87E0;          // incremented once per main-loop turn (end of 0x00013A80)

struct GuestRun {
    uint32_t address = 0;
    uint32_t size = 0;   // a multiple of 4
};
struct GuestRange {
    uint32_t begin = 0;   // guest addresses [begin, end), hashed as zero
    uint32_t end = 0;
};
struct Region {
    std::string name;
    std::vector<GuestRun> runs;
    std::vector<GuestRange> zeroed;   // sorted
};

// Where guest bytes are: the identity in jsrf.exe (the XBE and the arena are mapped at their guest addresses), buffers
// in tests. nullptr when [address, address + size) cannot be read.
using GuestBytes = std::function<const uint8_t*(uint32_t address, uint32_t size)>;

uint32_t read_guest_dword(const GuestBytes& memory, uint32_t address);   // 0 if unreadable
// The three regions for this frame, in log order; game_object has no run while *(0x0022FCE0) is 0 (ruling R9).
std::vector<Region> frame_regions(const GuestBytes& memory, const std::vector<xkrnl::MemoryRun>& heap);
// Ruling R7: each run's address and size as two words, then its bytes with the zeroed ranges as zeros.
uint64_t hash_region(const Region& region, const GuestBytes& memory);
// One run's bytes as the hash sees them (the frame dump writes these).
std::vector<uint8_t> run_bytes(const Region& region, const GuestRun& run, const GuestBytes& memory);
// The game tick of spec M4b-D8: *(*(0x0022FCE0) + 0x87E0), or 0 before the game object exists.
uint32_t game_tick(const GuestBytes& memory);

}  // namespace host::lockstep
```

Create `host/lockstep/regions.cpp`:

```cpp
#include "lockstep/regions.h"

#include <algorithm>
#include <cstring>

#include "lockstep/hasher/hasher.h"

namespace host::lockstep {
namespace {

// The region's zeroed ranges that fall inside `run`, as byte offsets from its start.
std::vector<ZeroedRange> zeroed_in(const Region& region, const GuestRun& run) {
    std::vector<ZeroedRange> out;
    const uint64_t run_end = uint64_t(run.address) + run.size;
    for (const GuestRange& z : region.zeroed) {
        const uint64_t begin = std::max<uint64_t>(z.begin, run.address);
        const uint64_t end = std::min<uint64_t>(z.end, run_end);
        if (begin < end) out.push_back({size_t(begin - run.address), size_t(end - run.address)});
    }
    return out;
}

}  // namespace

uint32_t read_guest_dword(const GuestBytes& memory, uint32_t address) {
    uint32_t value = 0;
    if (const uint8_t* p = memory(address, 4)) std::memcpy(&value, p, 4);
    return value;
}

std::vector<Region> frame_regions(const GuestBytes& memory, const std::vector<xkrnl::MemoryRun>& heap) {
    std::vector<Region> regions(3);
    regions[0].name = "game_globals";
    regions[0].runs = {{kGameGlobalsBegin, kGameGlobalsEnd - kGameGlobalsBegin}};
    regions[0].zeroed = {{kDebugObjectCount, kDebugObjectCount + 4}};
    regions[1].name = "game_object";
    if (const uint32_t game = read_guest_dword(memory, kGameObjectPointer)) {
        regions[1].runs = {{game, kGameObjectSize}};
        // Fps, Tps, Tpf (+0x7C, +0x80, +0x84) and Exec, Draw (two 64-bit counts at +0x87B8, +0x87C0): survey §9.4.
        regions[1].zeroed = {{game + 0x7C, game + 0x88}, {game + 0x87B8, game + 0x87C8}};
    }
    regions[2].name = "heap";
    for (const xkrnl::MemoryRun& r : heap) regions[2].runs.push_back({r.base, r.size});
    // Pre-flight P3: the game object lives in the heap, so its profiling words are excluded there too (hash_region and
    // run_bytes apply a range only to the runs that cover it).
    regions[2].zeroed = regions[1].zeroed;
    return regions;
}

uint64_t hash_region(const Region& region, const GuestBytes& memory) {
    Hasher h;
    for (const GuestRun& run : region.runs) {
        h.add_word(run.address);
        h.add_word(run.size);
        const uint8_t* bytes = memory(run.address, run.size);
        if (!bytes) continue;   // unreadable (never in jsrf.exe): only its address and size count
        const std::vector<ZeroedRange> zeroed = zeroed_in(region, run);
        h.add_words_zeroing(bytes, run.size, zeroed.data(), zeroed.size());
    }
    return h.finish();
}

std::vector<uint8_t> run_bytes(const Region& region, const GuestRun& run, const GuestBytes& memory) {
    std::vector<uint8_t> out(run.size, 0);
    if (const uint8_t* bytes = memory(run.address, run.size)) std::memcpy(out.data(), bytes, run.size);
    for (const ZeroedRange& z : zeroed_in(region, run)) {
        std::fill(out.begin() + ptrdiff_t(z.begin), out.begin() + ptrdiff_t(z.end), uint8_t(0));
    }
    return out;
}

uint32_t game_tick(const GuestBytes& memory) {
    const uint32_t game = read_guest_dword(memory, kGameObjectPointer);
    return game ? read_guest_dword(memory, game + kGameTickOffset) : 0;
}

}  // namespace host::lockstep
```

Create `host/lockstep/header.h`:

```cpp
#pragma once
// The header of hash logs and recordings (spec M4b-D9, §4.3; amendment A9):
//   # jsrf-lockstep 1
//   # xbe-sha1 <40 hex> arena 0x10000000 mode deterministic epoch 2001-11-15T00:00:00Z zcache warm
// --hash-compare refuses a reference whose header differs, naming the field.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::lockstep {

constexpr const char* kEpochText = "2001-11-15T00:00:00Z";   // spec M4b-D4's epoch, as the header writes it

struct LockstepHeader {
    std::string xbe_sha1;          // 40 lower-case hex digits
    uint32_t arena_base = 0;
    bool deterministic = false;
    std::string epoch = kEpochText;
    bool zcache_warm = false;
};

std::string format_header(const LockstepHeader& header);   // both lines, each ending in "\n"
// err: "line 1: ..." or "line 2: ...".
std::optional<LockstepHeader> parse_header(std::string_view first, std::string_view second, std::string& err);
// "<field>: reference <a>, this run <b>" for the first field that differs, in header order; nullopt if none.
std::optional<std::string> header_difference(const LockstepHeader& reference, const LockstepHeader& run);
// SHA-1 (the kernel's XcSHA*, src/xc_sha1.cpp) in lower-case hex.
std::string sha1_hex(const std::vector<uint8_t>& bytes);

}  // namespace host::lockstep
```

Create `host/lockstep/header.cpp`:

```cpp
#include "lockstep/header.h"

#include <xkrnl/functions.h>

#include <cstdio>
#include <sstream>

#include "symbols/csv.h"

namespace host::lockstep {
namespace {

std::string mode_name(bool deterministic) {
    return deterministic ? "deterministic" : "normal";
}

std::string cache_name(bool warm) {
    return warm ? "warm" : "cold";
}

}  // namespace

std::string format_header(const LockstepHeader& h) {
    return "# jsrf-lockstep 1\n# xbe-sha1 " + h.xbe_sha1 + " arena " + symbols::hex8(h.arena_base) + " mode " +
           mode_name(h.deterministic) + " epoch " + h.epoch + " zcache " + cache_name(h.zcache_warm) + "\n";
}

std::optional<LockstepHeader> parse_header(std::string_view first, std::string_view second, std::string& err) {
    if (first != "# jsrf-lockstep 1") {
        err = "line 1: expected '# jsrf-lockstep 1'";
        return std::nullopt;
    }
    std::istringstream in{std::string(second)};
    std::string hash, k_sha, sha, k_arena, arena, k_mode, mode, k_epoch, epoch, k_cache, cache;
    in >> hash >> k_sha >> sha >> k_arena >> arena >> k_mode >> mode >> k_epoch >> epoch >> k_cache >> cache;
    const bool shaped = hash == "#" && k_sha == "xbe-sha1" && sha.size() == 40 && k_arena == "arena" &&
                        arena.size() == 10 && arena.rfind("0x", 0) == 0 && k_mode == "mode" &&
                        (mode == "deterministic" || mode == "normal") && k_epoch == "epoch" && !epoch.empty() &&
                        k_cache == "zcache" && (cache == "warm" || cache == "cold");
    if (!shaped) {
        err = "line 2: expected '# xbe-sha1 <40 hex> arena 0x<8 hex> mode deterministic|normal epoch <time> zcache "
              "warm|cold'";
        return std::nullopt;
    }
    LockstepHeader h;
    h.xbe_sha1 = sha;
    h.arena_base = uint32_t(std::stoul(arena, nullptr, 16));
    h.deterministic = mode == "deterministic";
    h.epoch = epoch;
    h.zcache_warm = cache == "warm";
    return h;
}

std::optional<std::string> header_difference(const LockstepHeader& reference, const LockstepHeader& run) {
    const struct {
        const char* field;
        std::string a, b;
    } fields[] = {
        {"xbe-sha1", reference.xbe_sha1, run.xbe_sha1},
        {"arena", symbols::hex8(reference.arena_base), symbols::hex8(run.arena_base)},   // pre-flight P18
        {"mode", mode_name(reference.deterministic), mode_name(run.deterministic)},
        {"epoch", reference.epoch, run.epoch},
        {"zcache", cache_name(reference.zcache_warm), cache_name(run.zcache_warm)},
    };
    for (const auto& f : fields) {
        if (f.a != f.b) return std::string(f.field) + ": reference " + f.a + ", this run " + f.b;
    }
    return std::nullopt;
}

std::string sha1_hex(const std::vector<uint8_t>& bytes) {
    uint8_t context[116];   // the XDK's A_SHA_CTX (src/xc_sha1.cpp)
    uint8_t digest[20];
    xkrnl::XcSHAInit(context);
    xkrnl::XcSHAUpdate(context, const_cast<uint8_t*>(bytes.data()), xkrnl::ULONG(bytes.size()));
    xkrnl::XcSHAFinal(context, digest);
    std::string text;
    char two[3];
    for (uint8_t b : digest) {
        std::snprintf(two, sizeof two, "%02x", b);
        text += two;
    }
    return text;
}

}  // namespace host::lockstep
```

Create `host/lockstep/hash_log.h`:

```cpp
#pragma once
// The hash log (spec M4b §4.3): the header, then one line per presented frame,
//   frame <n> tick <game tick> game_globals=<16 hex> game_object=<16 hex> heap=<16 hex>
// written by HashLogWriter (flushed per line, ruling R15) and read back for --hash-compare by HashComparer.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "lockstep/header.h"

namespace host::lockstep {

struct RegionHash {
    std::string region;
    uint64_t hash = 0;
};
struct FrameRecord {
    uint64_t frame = 0;
    uint32_t tick = 0;
    std::vector<RegionHash> hashes;   // in region order
};

std::string format_frame(const FrameRecord& record);   // one line, ending in "\n"

struct HashLog {
    LockstepHeader header;
    std::vector<FrameRecord> frames;
};
// The whole log. A last line without its "\n" is ignored (the run that wrote it was ended mid-line, ruling R15); any
// other bad line is an error "line <n>: <reason>".
std::optional<HashLog> parse_hash_log(std::string_view text, std::string& err);

class HashLogWriter {
public:
    static std::unique_ptr<HashLogWriter> create(const std::filesystem::path& file, const LockstepHeader& header,
                                                 std::string& err);
    ~HashLogWriter();
    HashLogWriter(const HashLogWriter&) = delete;
    HashLogWriter& operator=(const HashLogWriter&) = delete;
    void write(const FrameRecord& record);

private:
    explicit HashLogWriter(std::FILE* out) : out_(out) {}
    std::FILE* out_;
};

class HashComparer {
public:
    explicit HashComparer(std::vector<FrameRecord> reference);
    struct Verdict {
        std::optional<std::string> divergence;   // "lockstep: diverged at frame <n> (tick <t>) in <region>[, ...]"
        std::optional<std::string> note;         // once: "lockstep: reference ends at frame <n>; ..." (amendment A8)
    };
    Verdict check(const FrameRecord& frame);
    size_t frames() const { return reference_.size(); }

private:
    std::map<uint64_t, FrameRecord> reference_;
    uint64_t last_frame_ = 0;
    bool told_end_ = false;
};

}  // namespace host::lockstep
```

Create `host/lockstep/hash_log.cpp`:

```cpp
#include "lockstep/hash_log.h"

#include <cinttypes>
#include <sstream>

namespace host::lockstep {
namespace {

bool parse_frame_line(const std::string& line, FrameRecord& r, std::string& reason) {
    std::istringstream in(line);
    std::string k_frame, k_tick;
    unsigned long long frame = 0;
    unsigned long tick = 0;
    if (!(in >> k_frame >> frame >> k_tick >> tick) || k_frame != "frame" || k_tick != "tick") {
        reason = "expected 'frame <n> tick <t> <region>=<hash> ...'";
        return false;
    }
    r.frame = frame;
    r.tick = uint32_t(tick);
    std::string field;
    while (in >> field) {
        const size_t eq = field.find('=');
        const std::string hex = eq == std::string::npos ? "" : field.substr(eq + 1);
        if (eq == 0 || hex.size() != 16 || hex.find_first_not_of("0123456789abcdef") != std::string::npos) {
            reason = "bad region hash '" + field + "'";
            return false;
        }
        r.hashes.push_back({field.substr(0, eq), std::stoull(hex, nullptr, 16)});
    }
    if (r.hashes.empty()) {
        reason = "no region hashes";
        return false;
    }
    return true;
}

}  // namespace

std::string format_frame(const FrameRecord& record) {
    std::string line = "frame " + std::to_string(record.frame) + " tick " + std::to_string(record.tick);
    char hex[24];
    for (const RegionHash& h : record.hashes) {
        std::snprintf(hex, sizeof hex, "%016" PRIx64, h.hash);
        line += " " + h.region + "=" + hex;
    }
    return line + "\n";
}

std::optional<HashLog> parse_hash_log(std::string_view text, std::string& err) {
    std::vector<std::string> lines;
    size_t start = 0;
    for (size_t nl = text.find('\n'); nl != std::string_view::npos; nl = text.find('\n', start)) {
        lines.emplace_back(text.substr(start, nl - start));
        start = nl + 1;
    }
    // Whatever follows the last "\n" is an incomplete line (ruling R15): ignored.
    if (lines.size() < 2) {
        err = "line 1: expected the two '# jsrf-lockstep' header lines";
        return std::nullopt;
    }
    HashLog log;
    const std::optional<LockstepHeader> header = parse_header(lines[0], lines[1], err);
    if (!header) return std::nullopt;
    log.header = *header;
    for (size_t i = 2; i < lines.size(); ++i) {
        if (lines[i].empty()) continue;
        FrameRecord r;
        std::string reason;
        if (!parse_frame_line(lines[i], r, reason)) {
            err = "line " + std::to_string(i + 1) + ": " + reason;
            return std::nullopt;
        }
        log.frames.push_back(std::move(r));
    }
    return log;
}

std::unique_ptr<HashLogWriter> HashLogWriter::create(const std::filesystem::path& file, const LockstepHeader& header,
                                                     std::string& err) {
    std::FILE* out = nullptr;
    // _wfopen_s: the host is Windows-only, and the path may hold characters outside the ANSI code page.
    if (_wfopen_s(&out, file.c_str(), L"wb") != 0 || !out) {
        err = "cannot create the hash log " + file.string();
        return nullptr;
    }
    std::fputs(format_header(header).c_str(), out);
    std::fflush(out);
    return std::unique_ptr<HashLogWriter>(new HashLogWriter(out));
}

HashLogWriter::~HashLogWriter() {
    std::fclose(out_);
}

void HashLogWriter::write(const FrameRecord& record) {
    // Flushed per line (ruling R15): jsrf.exe ends with ExitProcess, which does not flush C streams.
    std::fputs(format_frame(record).c_str(), out_);
    std::fflush(out_);
}

HashComparer::HashComparer(std::vector<FrameRecord> reference) {
    for (FrameRecord& r : reference) {
        last_frame_ = std::max(last_frame_, r.frame);
        reference_[r.frame] = std::move(r);
    }
}

HashComparer::Verdict HashComparer::check(const FrameRecord& frame) {
    Verdict v;
    if (frame.frame > last_frame_) {
        if (!told_end_) {
            told_end_ = true;
            v.note = "lockstep: reference ends at frame " + std::to_string(last_frame_) +
                     "; later frames are not compared";
        }
        return v;
    }
    const auto it = reference_.find(frame.frame);
    std::string regions;
    for (const RegionHash& h : frame.hashes) {
        bool same = false;
        if (it != reference_.end()) {
            for (const RegionHash& r : it->second.hashes) same = same || (r.region == h.region && r.hash == h.hash);
        }
        if (!same) regions += (regions.empty() ? "" : ", ") + h.region;
    }
    if (!regions.empty()) {
        v.divergence = "lockstep: diverged at frame " + std::to_string(frame.frame) + " (tick " +
                       std::to_string(frame.tick) + ") in " + regions;
    }
    return v;
}

}  // namespace host::lockstep
```

(`#include <algorithm>` for `std::max`.)

Create `host/lockstep/poke.h`:

```cpp
#pragma once
// --poke <addr>=<dword>@<frame> (spec M4b-D11): writes one guest dword just before that frame's hash, a planted
// divergence for exit criterion 3.
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace host::lockstep {

// The mapped XBE (host/reserve.asm's reservation, survey §1.1): the only memory --poke may write.
constexpr uint32_t kXbeImageBegin = 0x00011000;
constexpr uint32_t kXbeImageEnd = 0x00289000;

struct Poke {
    uint32_t address = 0;
    uint32_t value = 0;
    uint64_t frame = 0;   // from 1, as frames are numbered
};

// Address and value are hex with "0x"; the frame is decimal. err says what is wrong.
std::optional<Poke> parse_poke(std::string_view text, std::string& err);

}  // namespace host::lockstep
```

Create `host/lockstep/poke.cpp`:

```cpp
#include "lockstep/poke.h"

#include <cstdlib>
#include <string>

namespace host::lockstep {
namespace {

constexpr const char* kPokeFormat = "--poke needs <address>=<dword>@<frame>, for example 0x0022E58C=0x12345678@3000";

bool parse_hex32(std::string_view text, uint32_t& value) {
    if (text.size() < 3 || text.size() > 10 || text.substr(0, 2) != "0x") return false;
    const std::string digits(text.substr(2));
    if (digits.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos) return false;
    value = uint32_t(std::strtoul(digits.c_str(), nullptr, 16));
    return true;
}

}  // namespace

std::optional<Poke> parse_poke(std::string_view text, std::string& err) {
    const size_t eq = text.find('=');
    const size_t at = text.find('@');
    Poke p;
    const bool parsed = eq != std::string_view::npos && at != std::string_view::npos && eq < at &&
                        parse_hex32(text.substr(0, eq), p.address) &&
                        parse_hex32(text.substr(eq + 1, at - eq - 1), p.value);
    const std::string frame(at == std::string_view::npos ? "" : text.substr(at + 1));
    if (!parsed || frame.empty() || frame.find_first_not_of("0123456789") != std::string::npos ||
        std::strtoull(frame.c_str(), nullptr, 10) == 0) {
        err = kPokeFormat;
        return std::nullopt;
    }
    p.frame = std::strtoull(frame.c_str(), nullptr, 10);
    if (p.address % 4 != 0 || p.address < kXbeImageBegin || p.address > kXbeImageEnd - 4) {
        err = "--poke: the address must be 4-byte aligned and inside the mapped XBE (0x00011000-0x00289000)";
        return std::nullopt;
    }
    return p;
}

}  // namespace host::lockstep
```

Create `host/lockstep/zcache.h`:

```cpp
#pragma once
// Whether the Z: cache is warm (spec M4b-D9, plan ruling R14; survey §8.4): a deterministic run is comparable only
// from a warm cache, because the first-run D: -> Z: copy is slow and QPC-checked (M4 survey §6 item 5).
#include <filesystem>

namespace host::lockstep {

// The file whose presence says the boot-time copy reached its end (survey §8.4), relative to a cache partition folder.
constexpr const char* kWarmCacheMarker = "Media/Stage/Stg00_.bin";

// True when some <userdata>/cache/<n> (n = 3, 4, 5) holds kWarmCacheMarker (compared without regard to case, as FATX
// names are) and no file under <userdata>/cache ends in '~' (a copy the game had not finished renaming).
bool zcache_warm(const std::filesystem::path& userdata);

}  // namespace host::lockstep
```

Create `host/lockstep/zcache.cpp`:

```cpp
#include "lockstep/zcache.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <system_error>

namespace host::lockstep {
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

bool zcache_warm(const std::filesystem::path& userdata) {
    namespace fs = std::filesystem;
    const fs::path cache = userdata / "cache";
    std::error_code ec;
    if (!fs::is_directory(cache, ec)) return false;
    bool marker_found = false;
    const std::string marker = lower(kWarmCacheMarker);
    for (const fs::directory_entry& e : fs::recursive_directory_iterator(cache, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string name = e.path().filename().string();
        if (!name.empty() && name.back() == '~') return false;   // a copy in progress
        const fs::path relative = fs::relative(e.path(), cache, ec);   // <n>/Media/Stage/Stg00_.bin
        const std::string text = lower(relative.generic_string());
        const size_t slash = text.find('/');
        const std::string partition = slash == std::string::npos ? "" : text.substr(0, slash);
        if ((partition == "3" || partition == "4" || partition == "5") && text.substr(slash + 1) == marker)
            marker_found = true;
    }
    return marker_found;
}

}  // namespace host::lockstep
```

(If survey §8.4 named a different marker, `kWarmCacheMarker` takes that path; the test uses the constant.)

Create `host/lockstep/frame_dump.h`:

```cpp
#pragma once
// --dump-frame <n> --dump-dir <folder> (spec M4b-D11): one frame's hashed regions as <region>.bin (each run's bytes as
// the hash saw them, the runs one after another) and map.txt:
//   # jsrf-lockstep-dump 1
//   # frame <n> tick <t>
//   <region> 0x<offset in the .bin> 0x<guest address> 0x<size>     one line per run
// tools/lockstep_diff.py compares two such folders. They hold game memory: the folder must be outside the repository.
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "lockstep/regions.h"

namespace host::lockstep {

bool write_frame_dump(const std::filesystem::path& dir, uint64_t frame, uint32_t tick,
                      const std::vector<Region>& regions, const GuestBytes& memory, std::string& err);

}  // namespace host::lockstep
```

Create `host/lockstep/frame_dump.cpp`:

```cpp
#include "lockstep/frame_dump.h"

#include <cstdio>
#include <fstream>

namespace host::lockstep {

bool write_frame_dump(const std::filesystem::path& dir, uint64_t frame, uint32_t tick,
                      const std::vector<Region>& regions, const GuestBytes& memory, std::string& err) {
    std::string map = "# jsrf-lockstep-dump 1\n# frame " + std::to_string(frame) + " tick " + std::to_string(tick) + "\n";
    for (const Region& region : regions) {
        const std::filesystem::path file = dir / (region.name + ".bin");
        std::ofstream out(file, std::ios::binary);
        uint64_t offset = 0;
        for (const GuestRun& run : region.runs) {
            const std::vector<uint8_t> bytes = run_bytes(region, run, memory);
            out.write(reinterpret_cast<const char*>(bytes.data()), std::streamsize(bytes.size()));
            char line[160];
            std::snprintf(line, sizeof line, "%s 0x%08llX 0x%08X 0x%08X\n", region.name.c_str(),
                          static_cast<unsigned long long>(offset), run.address, run.size);
            map += line;
            offset += run.size;
        }
        if (!out) {
            err = "cannot write " + file.string();
            return false;
        }
    }
    std::ofstream map_file(dir / "map.txt", std::ios::binary);
    map_file << map;
    if (!map_file) {
        err = "cannot write " + (dir / "map.txt").string();
        return false;
    }
    return true;
}

}  // namespace host::lockstep
```

- [ ] **Step 6: The frame hook**

Create `host/lockstep/frame_lockstep.h`:

```cpp
#pragma once
// What jsrf.exe does at every presented frame for lockstep (spec M4b-D8, D11; plan ruling R8), called from Swap on
// the game thread: the pokes due at this frame, the three region hashes, the hash-log line, the dump, and the
// comparison with a reference, which stops the run with exit code 3 at the first difference.
#include <xkrnl/kernel.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "lockstep/hash_log.h"
#include "lockstep/header.h"
#include "lockstep/poke.h"
#include "lockstep/regions.h"

namespace host::lockstep {

struct LockstepOptions {
    std::filesystem::path hash_log;       // --hash-log
    std::filesystem::path hash_compare;   // --hash-compare
    std::vector<Poke> pokes;              // --poke
    std::optional<uint64_t> dump_frame;   // --dump-frame
    std::filesystem::path dump_dir;       // --dump-dir
    bool any() const { return !hash_log.empty() || !hash_compare.empty() || !pokes.empty() || dump_frame.has_value(); }
};

// What the hook needs from the host, so tests can give a fake guest.
struct LockstepEnv {
    GuestBytes bytes;
    std::function<uint32_t*(uint32_t address)> writable_dword;     // --poke's target
    std::function<std::vector<xkrnl::MemoryRun>()> heap_runs;      // Kernel::committed_virtual_memory
    std::function<void(const std::string& line)> log;
    std::function<void(unsigned code, const std::string& line)> stop;   // jsrf.exe: runtime::end_process
};

class FrameLockstep {
public:
    // Opens the hash log and reads and checks the reference. nullptr with err set if a file cannot be read or
    // written, the reference is malformed, or its header differs ("--hash-compare <file>: <field>: ...").
    static std::unique_ptr<FrameLockstep> create(const LockstepOptions& options, const LockstepHeader& header,
                                                 LockstepEnv env, std::string& err);
    void on_frame(uint64_t frame);

private:
    FrameLockstep(LockstepOptions options, LockstepEnv env) : options_(std::move(options)), env_(std::move(env)) {}
    LockstepOptions options_;
    LockstepEnv env_;
    std::unique_ptr<HashLogWriter> writer_;
    std::unique_ptr<HashComparer> comparer_;
};

}  // namespace host::lockstep
```

Create `host/lockstep/frame_lockstep.cpp`:

```cpp
#include "lockstep/frame_lockstep.h"

#include <cstdio>
#include <fstream>
#include <sstream>

#include "lockstep/frame_dump.h"

namespace host::lockstep {

std::unique_ptr<FrameLockstep> FrameLockstep::create(const LockstepOptions& options, const LockstepHeader& header,
                                                     LockstepEnv env, std::string& err) {
    std::unique_ptr<FrameLockstep> lockstep(new FrameLockstep(options, std::move(env)));
    if (!options.hash_compare.empty()) {
        // Amendment A8: the whole reference is read now, so a bad one is refused before the guest starts.
        std::ifstream in(options.hash_compare, std::ios::binary);
        std::stringstream text;
        text << in.rdbuf();
        const std::string where = "--hash-compare " + options.hash_compare.string() + ": ";
        if (!in) {
            err = where + "cannot read it";
            return nullptr;
        }
        std::optional<HashLog> reference = parse_hash_log(text.str(), err);
        if (!reference) {
            err = where + err;
            return nullptr;
        }
        if (const std::optional<std::string> difference = header_difference(reference->header, header)) {
            err = where + *difference;
            return nullptr;
        }
        lockstep->comparer_ = std::make_unique<HashComparer>(std::move(reference->frames));
        lockstep->env_.log("lockstep: comparing with " + options.hash_compare.string() + " (" +
                           std::to_string(lockstep->comparer_->frames()) + " frames)");
    }
    if (!options.hash_log.empty()) {
        lockstep->writer_ = HashLogWriter::create(options.hash_log, header, err);
        if (!lockstep->writer_) return nullptr;
        lockstep->env_.log("lockstep: hash log " + options.hash_log.string());
    }
    return lockstep;
}

void FrameLockstep::on_frame(uint64_t frame) {
    // Ruling R8: pokes, hashes, the log line, the dump, then the comparison.
    for (const Poke& p : options_.pokes) {
        if (p.frame != frame) continue;
        *env_.writable_dword(p.address) = p.value;
        char line[96];
        std::snprintf(line, sizeof line, "lockstep: poked 0x%08X = 0x%08X at frame %llu", p.address, p.value,
                      static_cast<unsigned long long>(frame));
        env_.log(line);
    }
    const std::vector<Region> regions = frame_regions(env_.bytes, env_.heap_runs());
    FrameRecord record;
    record.frame = frame;
    record.tick = game_tick(env_.bytes);
    for (const Region& r : regions) record.hashes.push_back({r.name, hash_region(r, env_.bytes)});
    if (writer_) writer_->write(record);
    if (options_.dump_frame == frame) {
        std::string err;
        if (write_frame_dump(options_.dump_dir, frame, record.tick, regions, env_.bytes, err)) {
            env_.log("lockstep: frame " + std::to_string(frame) + " dumped to " + options_.dump_dir.string());
        } else {
            env_.log("lockstep: dump of frame " + std::to_string(frame) + " failed: " + err);
        }
    }
    if (comparer_) {
        const HashComparer::Verdict v = comparer_->check(record);
        if (v.note) env_.log(*v.note);
        if (v.divergence) env_.stop(3, *v.divergence);
    }
}

}  // namespace host::lockstep
```

Add `lockstep/regions.cpp lockstep/header.cpp lockstep/hash_log.cpp lockstep/poke.cpp lockstep/zcache.cpp lockstep/frame_dump.cpp lockstep/frame_lockstep.cpp` to `jsrf_host_core`.

- [ ] **Step 7: `lockstep_diff.py`**

Create `tools/lockstep_diff.py`:

```python
#!/usr/bin/env python3
"""Names the first differing dword of two --dump-frame folders (spec M4b section 4.3, M4b-D11).

usage: lockstep_diff.py <dump folder A> <dump folder B>

Each folder holds <region>.bin and map.txt, as `jsrf.exe --dump-frame <n> --dump-dir <folder>` writes them; map.txt
lists each region's runs of guest memory in the order its .bin file holds them:
    <region> 0x<offset in the .bin> 0x<guest address> 0x<size>
Prints "first difference at 0x<addr> (<region> +0x<offset>): 0x<a> vs 0x<b>" (offset within the region's .bin) and
exits 1 when the dumps differ; prints "no difference" and exits 0 when they are equal; exits 2 on a usage or file
error. Regions are compared in log order (game_globals, game_object, heap). Runs at different addresses or of different
sizes are reported as "layout differs in <region>: <runs A> vs <runs B>" (exit 1).
"""
import sys
from pathlib import Path

REGIONS = ("game_globals", "game_object", "heap")
CHUNK = 1 << 16   # equal chunks are skipped whole; only a differing chunk is searched dword by dword


def read_map(folder):
    runs = {name: [] for name in REGIONS}
    for number, line in enumerate((folder / "map.txt").read_text(encoding="utf-8").splitlines(), start=1):
        if not line or line.startswith("#"):
            continue
        fields = line.split()
        if len(fields) != 4 or fields[0] not in runs:
            raise ValueError(f"{folder / 'map.txt'}: line {number}: expected '<region> <offset> <address> <size>'")
        runs[fields[0]].append(tuple(int(f, 16) for f in fields[1:]))
    return runs


def describe(runs):
    return ", ".join(f"0x{address:08X}+0x{size:X}" for _, address, size in runs) or "none"


def first_difference(dir_a, dir_b):
    """The report line for the first difference, or None when the dumps are equal."""
    map_a, map_b = read_map(dir_a), read_map(dir_b)
    for region in REGIONS:
        runs_a, runs_b = map_a[region], map_b[region]
        if [r[1:] for r in runs_a] != [r[1:] for r in runs_b]:
            return f"layout differs in {region}: {describe(runs_a)} vs {describe(runs_b)}"
        data_a = (dir_a / f"{region}.bin").read_bytes()
        data_b = (dir_b / f"{region}.bin").read_bytes()
        for offset, address, size in runs_a:
            for chunk in range(0, size, CHUNK):
                start, end = offset + chunk, offset + min(size, chunk + CHUNK)
                if data_a[start:end] == data_b[start:end]:
                    continue
                for at in range(start, end, 4):
                    a = int.from_bytes(data_a[at:at + 4], "little")
                    b = int.from_bytes(data_b[at:at + 4], "little")
                    if a != b:
                        return (f"first difference at 0x{address + (at - offset):08X} ({region} +0x{at:X}): "
                                f"0x{a:08X} vs 0x{b:08X}")
    return None


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    try:
        line = first_difference(Path(argv[1]), Path(argv[2]))
    except (OSError, ValueError) as e:
        print(f"lockstep_diff: {e}", file=sys.stderr)
        return 2
    print(line if line else "no difference")
    return 1 if line else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
```

`python tools/test_lockstep_diff.py` → `OK` (5 tests).

- [ ] **Step 8: The options, the Swap hook, the recording header, boot**

`xd3d8.h`, `Services`: add last

```cpp
    // Called by Swap with the presented frame's number, on the game thread, after the frame is handed over and before
    // the vblank wait: the host's per-frame lockstep hash (spec M4b-D8). Null: nothing (normal runs, tests).
    void (*frame_presented)(uint64_t frame) = nullptr;
```

`present.cpp`, in `D3DDevice_Swap`, right after `if (g_services.frames) g_services.frames->push(std::move(frame));`:

```cpp
    if (g_services.frame_presented) g_services.frame_presented(d.frames_presented);   // spec M4b-D8
```

`recording_input.h/.cpp`: `create(xapi::InputSource& inner, const std::filesystem::path& file, std::string& err, const std::string& preamble = {})`, with the comment "`preamble` (the lockstep header's two comment lines, spec M4b-D9, amendment A9) is written before kScriptHeader", and in `create`, before the `kScriptHeader` line: `if (!preamble.empty()) std::fputs(preamble.c_str(), out);`.

`cli.h`: include `"lockstep/poke.h"`; in `Options`:

```cpp
    std::filesystem::path hash_log;       // --hash-log <file>: one hash line per presented frame (spec M4b §4.3)
    std::filesystem::path hash_compare;   // --hash-compare <file>: stop with exit code 3 at the first difference
    std::vector<lockstep::Poke> pokes;    // --poke <addr>=<dword>@<frame> (developer option, M4b-D11)
    std::optional<uint64_t> dump_frame;   // --dump-frame <n> (developer option, M4b-D11)
    std::filesystem::path dump_dir;       // --dump-dir <folder>, an existing folder outside the repository
```

`cli.cpp`: `--hash-log`, `--hash-compare` and `--dump-dir` join the "one value" path flags (`target = &o.hash_log` ...). Before that block:

```cpp
        if (a == "--poke") {
            if (i + 1 >= argc) {
                err = "--poke needs a value";
                return std::nullopt;
            }
            const std::optional<lockstep::Poke> poke = lockstep::parse_poke(argv[++i], err);
            if (!poke) return std::nullopt;
            o.pokes.push_back(*poke);
            continue;
        }
        if (a == "--dump-frame") {
            std::vector<uint64_t> one;
            if (i + 1 >= argc || !parse_frame_list(argv[++i], one) || one.size() != 1 || one[0] == 0) {
                err = "--dump-frame needs one frame number from 1";
                return std::nullopt;
            }
            o.dump_frame = one[0];
            continue;
        }
```

After the loop, with the other checks:

```cpp
    // Amendment A8: the lockstep options' rules.
    if (!o.pokes.empty() && !o.deterministic) {
        err = "--poke needs --deterministic";
        return std::nullopt;
    }
    if (o.dump_frame.has_value() != !o.dump_dir.empty()) {
        err = "--dump-frame and --dump-dir go together";
        return std::nullopt;
    }
    if (o.dump_frame && !o.deterministic) {
        err = "--dump-frame needs --deterministic";
        return std::nullopt;
    }
    if (!o.dump_dir.empty() && !std::filesystem::is_directory(o.dump_dir, ec)) {
        err = "--dump-dir: folder does not exist";
        return std::nullopt;
    }
    if (!o.hash_compare.empty() && !std::filesystem::is_regular_file(o.hash_compare, ec)) {
        err = "--hash-compare: file does not exist";
        return std::nullopt;
    }
    if (!o.hash_log.empty()) {
        const std::filesystem::path folder = o.hash_log.parent_path();
        if (!folder.empty() && !std::filesystem::is_directory(folder, ec)) {
            err = "--hash-log: folder does not exist";
            return std::nullopt;
        }
        if (!o.hash_compare.empty() &&
            std::filesystem::weakly_canonical(o.hash_log, ec) == std::filesystem::weakly_canonical(o.hash_compare, ec)) {
            err = "--hash-log must name a different file than --hash-compare";
            return std::nullopt;
        }
    }
```

(`ec` is declared before the existing input-file checks; put these after it, and the `--unpaced` check of Task 6 stays first. In the `refused` test the `--dump-frame 5` without `--dump-dir` case has `--deterministic`, so "go together" fires before "needs --deterministic"; keep the order above.) Extend `kUsage` with `[--hash-log <file>] [--hash-compare <file>] [--poke <addr>=<dword>@<frame>] [--dump-frame <n> --dump-dir <folder>]`.

`boot.cpp`: includes `lockstep/frame_lockstep.h`, `lockstep/zcache.h`. In the anonymous namespace:

```cpp
// The frame hook Swap calls (xd3d8::Services::frame_presented is a plain function pointer). Set before the guest
// runs and never freed, like g_runtime.
lockstep::FrameLockstep* g_frame_lockstep = nullptr;
void on_frame_presented(uint64_t frame) {
    g_frame_lockstep->on_frame(frame);
}
```

Right before the `xd3d8::set_services(...)` call:

```cpp
    // Lockstep (spec M4b-D8, D9, D11): the header every hash log and recording carries, and the frame hook.
    lockstep::LockstepHeader lockstep_header;
    lockstep_header.xbe_sha1 = lockstep::sha1_hex(rt.xbe_file());
    lockstep_header.arena_base = uint32_t(uintptr_t(arena.base));
    lockstep_header.deterministic = o.deterministic;
    lockstep_header.zcache_warm = lockstep::zcache_warm(o.userdata);
    if (o.deterministic && !lockstep_header.zcache_warm)
        log::write(log::Level::Warn, "lockstep: cold Z: cache, this run is not comparable");
    lockstep::LockstepOptions lockstep_options;
    lockstep_options.hash_log = o.hash_log;
    lockstep_options.hash_compare = o.hash_compare;
    lockstep_options.pokes = o.pokes;
    lockstep_options.dump_frame = o.dump_frame;
    lockstep_options.dump_dir = o.dump_dir;
    if (lockstep_options.any()) {
        lockstep::LockstepEnv env;
        // The XBE and the arena are mapped at their guest addresses (spec §6.1, M4b-D2): guest address = host pointer.
        env.bytes = [](uint32_t address, uint32_t) { return reinterpret_cast<const uint8_t*>(uintptr_t(address)); };
        env.writable_dword = [](uint32_t address) { return reinterpret_cast<uint32_t*>(uintptr_t(address)); };
        env.heap_runs = [&rt] { return rt.kernel().committed_virtual_memory(); };
        env.log = [](const std::string& line) { log::write(log::Level::Info, "%s", line.c_str()); };
        env.stop = [](unsigned code, const std::string& line) { runtime::end_process(code, line.c_str()); };
        // Never freed: Swap calls it until the process ends.
        g_frame_lockstep = lockstep::FrameLockstep::create(lockstep_options, lockstep_header, env, err).release();
        if (!g_frame_lockstep) return fail(err);
    }
```

and the `set_services` call becomes `xd3d8::Services{&rt.frames(), ..., ..., g_frame_lockstep ? &on_frame_presented : nullptr}`. The recorder gets the header: `input::RecordingInput::create(*input_source, o.record, err, lockstep::format_header(lockstep_header))`. Update `boot.h`'s exit codes: "3: --hash-compare found a difference (`lockstep: diverged at frame <n> ...`)".

- [ ] **Step 9: Run the tests and see them pass**

`build.ps1 -Preset win-x86-debug -NoTest`; `jsrf_tests.exe --test-case="*hasher*,*zeroed*,*region*,*header*,*sha1_hex*,*frame lines*,*comparer*,*reference*,*parse_poke*,*Z: cache*,*poke is caught*,*frame_presented*,*lockstep header*,*lockstep options*"` → pass; the whole `jsrf_tests.exe`; `python tools/test_lockstep_diff.py` → OK.

- [ ] **Step 10: A hash-logged boot, and the hash cost**

Make a warm `--userdata` (a normal boot of survey §8.4's warm-up length with `new_game.txt`), then two deterministic unpaced boots from fresh copies of it (`Copy-Item -Recurse`), each with `--hash-log`, `--input-script new_game.txt`, `--run-for 75`:

```powershell
& $exe --xbe $xbe --userdata $copy1 --hidden-window --deterministic --unpaced --run-for 75 --input-script $script --hash-log "$env:TEMP\jsrf_m4b_t7_h1.txt" --log "$env:TEMP\jsrf_m4b_t7_1.log"
& $exe --xbe $xbe --userdata $copy2 --hidden-window --deterministic --unpaced --run-for 75 --input-script $script --hash-log "$env:TEMP\jsrf_m4b_t7_h2.txt" --log "$env:TEMP\jsrf_m4b_t7_2.log"
```

Expected: both exit 0; no `lockstep: cold Z: cache`; the hash logs start with the header (`zcache warm`, `mode deterministic`, `arena 0x10000000`) and hold one line per frame. Compare them (`Compare-Object (Get-Content h1) (Get-Content h2) | Select-Object -First 5`): identical is the goal of Task 8; if they differ here, note the first differing frame and region for Task 8 (do not fix it in this task). Note each run's host seconds against Task 6's (the hash's cost).

A normal boot (no lockstep option) logs no `lockstep:` line, and `integration_input`'s recording check still passes (both presets in full, x86 with `-Xbe`).

- [ ] **Step 11: README, the spec, commit**

`README.md`: options table rows for `--hash-log <file>` ("writes the header and one line `frame <n> tick <t> game_globals=<hash> game_object=<hash> heap=<hash>` per presented frame; works in both modes") and `--hash-compare <file>` ("compares every presented frame with that log; the first difference ends the run with exit code 3 and `lockstep: diverged at frame <n> (tick <t>) in <region>`; a reference with a different header is refused at start, exit code 1, naming the field"); exit code `3`; a "Developer options" subsection with `--poke <addr>=<dword>@<frame>` and `--dump-frame <n> --dump-dir <folder>` (folder outside the repository: dumps hold game memory) and how to find the dword: run both runs again with `--dump-frame <n>`, then `python tools/lockstep_diff.py <dirA> <dirB>`; the warm-cache rule (first run a normal boot to fill `Z:`; a deterministic run on a cold cache logs `lockstep: cold Z: cache, this run is not comparable`); recordings start with the same header. In the M4b spec: A8 into M4b-D11 and §4.3, A9 into M4b-D9.

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add host/lockstep/hasher/CMakeLists.txt host/lockstep/hasher/hasher.h host/lockstep/hasher/hasher.cpp host/lockstep/regions.h host/lockstep/regions.cpp host/lockstep/header.h host/lockstep/header.cpp host/lockstep/hash_log.h host/lockstep/hash_log.cpp host/lockstep/frame_dump.h host/lockstep/frame_dump.cpp host/lockstep/poke.h host/lockstep/poke.cpp host/lockstep/zcache.h host/lockstep/zcache.cpp host/lockstep/frame_lockstep.h host/lockstep/frame_lockstep.cpp host/CMakeLists.txt host/cli.h host/cli.cpp host/boot.h host/boot.cpp host/input/recording_input.h host/input/recording_input.cpp libs/xd3d8/include/xd3d8/xd3d8.h libs/xd3d8/src/present.cpp tools/lockstep_diff.py tools/test_lockstep_diff.py CMakeLists.txt tests/host/test_lockstep_hash.cpp tests/host/test_lockstep_log.cpp tests/host/test_frame_lockstep.cpp tests/host/test_log_cli.cpp tests/host/test_input_sources.cpp tests/xd3d8/test_present.cpp tests/CMakeLists.txt README.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Lockstep hashes (M4b-D8, D9, D11): per-frame region hashes in Swap, the header, --hash-log and --hash-compare (exit code 3), --poke, --dump-frame and tools/lockstep_diff.py" -m "The hasher is its own library, optimised in every configuration; only committed heap pages are hashed. Spec amendments A8, A9." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

### Task 8: The lockstep integration test and the widening attempt

Spec §1 criteria 1, 2, 3 and 5, §5 Verification (`integration_lockstep`, `RESOURCE_LOCK jsrf_boot`), M4b-D8 (the widening attempt), risk M4b-R5; amendment A10; survey §8.3, §8.4.

**Files:**
- Create: `tests/integration/test_lockstep.cpp`
- Modify: `tests/integration/integration_helpers.h` (the stage-marker and pacing checks move here from `test_input.cpp`), `tests/integration/test_input.cpp` (uses them), `tests/CMakeLists.txt`, `CMakeLists.txt` (root: `find_package(Python3)` moves before `add_subdirectory(tests)`), `host/lockstep/regions.h` (the widening, if it holds), `docs/superpowers/notes/2026-10-05-m4b-survey.md` (new §10), `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (A10; the widening's outcome in M4b-D8)

**Interfaces:**
- Consumes: everything from Tasks 3–7; `host::lockstep::parse_hash_log`, `host::lockstep::zcache_warm` (linked through `jsrf_host_core`, as M4a's input test does with the script parser); `tools/lockstep_diff.py`; survey §8.3 (run times), §8.4 (warm-up length); the host times Task 6 Step 10 and Task 7 Step 10 measured.
- Produces: ctest `integration_lockstep` (`jsrf_integration_tests --test-case=lockstep:*`); `integration` now also excludes `lockstep:*`; `integration_helpers.h` gains `bool opened(...)`, `bool read_of(...)`, `kStageBgmOpen`, `kStageReads`, `bool stage_entered(const std::vector<LogLine>&, std::string& why)`, `int check_title_pacing(...)`.

- [ ] **Step 1: Size the runs**

From the measurements so far, fix the test's numbers (write each with its source in the comment above it):
- `kRunForVirtualSeconds`: virtual seconds that give at least 4000 presented frames (Task 6 Step 10: 75 gave `<frames>`; 4000 frames at 59.94 Hz are 66.7 s plus the boot before the first frame). Keep 75 unless Task 6 found fewer than 4100 frames, then raise it to the next multiple of 5 that gives 4100.
- `kDeterministicBootSeconds`: twice the slowest host time of a hash-logged unpaced run (Task 7 Step 10), rounded up to a multiple of 30.
- `kWarmupSeconds`: survey §8.4's warm-up length.
- The ctest TIMEOUT: one warm-up boot, five deterministic unpaced boots (A, B, C, the replay D, the poke run E, which stops at frame 3000 and is counted as a whole run anyway) and one paced boot of 60 s, each with run()'s 5 s extra wait: `(kWarmupSeconds + 60 + 5) + 5 * (kDeterministicBootSeconds + 5) + (60 + 60 + 5)`, rounded up to a multiple of 50.

- [ ] **Step 2: Move the shared checks into the helpers**

Move `lower`, `kStageBgmOpen`, `kStageReads`, `opened` and `read_of` from `test_input.cpp`'s anonymous namespace into `integration_helpers.h` (namespace `integration`, `inline`, unchanged), add `#include <cctype>` there, and add two helpers built from `check_stage_boot`'s loops:

```cpp
// Spec M4a §1 criterion 1's stage marker (the g_park BGM open, then the two cache-partition reads, in this order): true
// if the lines hold it; otherwise `why` says which part is missing.
inline bool stage_entered(const std::vector<LogLine>& lines, std::string& why) {
    size_t next = 0;
    bool found = false;
    for (size_t i = 0; i < lines.size() && !found; ++i) {
        if (opened(lines[i].text, kStageBgmOpen)) {
            found = true;
            next = i + 1;
        }
    }
    if (!found) {
        why = std::string("no successful open of a path containing ") + kStageBgmOpen + ": New Game was not started";
        return false;
    }
    for (const char* marker : kStageReads) {
        found = false;
        for (size_t i = next; i < lines.size() && !found; ++i) {
            if (read_of(lines[i].text, marker)) {
                found = true;
                next = i + 1;
            }
        }
        if (!found) {
            why = std::string("no read of a path containing ") + marker + " after the previous stage marker line";
            return false;
        }
    }
    return true;
}

// The M3a/M3b pacing check (plan M4a ruling R12): every `frame <n>: <fps> fps, game QPC drift <d>%` line after
// `title_ms` must read 59.94 fps +/- 5% and a drift within 1%. Returns the number of lines checked; each failing line is
// reported through CHECK_MESSAGE and sets `ok` to false.
inline int check_title_pacing(const std::vector<LogLine>& lines, uint64_t title_ms, bool& ok) {
    int checked = 0;
    for (const LogLine& l : lines) {
        unsigned long long n = 0;
        double fps = 0, drift = 0;
        if (sscanf_s(l.text.c_str(), "frame %llu: %lf fps, game QPC drift %lf%%", &n, &fps, &drift) != 3) continue;
        if (l.ms <= title_ms) continue;
        ++checked;
        const bool fps_ok = std::abs(fps - 59.94) <= 0.05 * 59.94;
        const bool drift_ok = std::abs(drift) <= 1.0;
        ok = ok && fps_ok && drift_ok;
        CHECK_MESSAGE(fps_ok, "pacing ", fps, " fps is outside 59.94 +/- 5%: ", l.text);
        CHECK_MESSAGE(drift_ok, "game QPC drift ", drift, "% is beyond 1%: ", l.text);
    }
    return checked;
}
```

(`#include <cmath>` and `<cstdio>` in the header.) In `test_input.cpp`, `check_stage_boot` uses `stage_entered` (CHECK_RUN on its result with `why`, keeping the MESSAGE lines that name the found times if you keep the loops' bookkeeping; the simplest correct change is `std::string why; CHECK_RUN(stage_entered(b.lines, why), why);`) and `check_title_pacing` for its pacing loop (the TRAP/CRASH/run-for checks stay in its own loop). `integration_input` must still pass unchanged in what it checks.

- [ ] **Step 3: Write the lockstep integration test**

Root `CMakeLists.txt`: move `find_package(Python3 COMPONENTS Interpreter REQUIRED)` above `add_subdirectory(tests)` (the integration test needs `Python3_EXECUTABLE`; the two Python ctests stay where they are).

`tests/CMakeLists.txt`, in the `JSRF_BUILD_HOST` integration block: add `integration/test_lockstep.cpp` to `jsrf_integration_tests`, add `JSRF_PYTHON="${Python3_EXECUTABLE}"` to its `target_compile_definitions`, change the `integration` test to `--test-case-exclude=input:*,lockstep:*`, and add:

```cmake
  # Spec M4b §5: deterministic runs of the real game (criteria 1, 2, 3, 5). Its own test because of its length. TIMEOUT:
  # a warm-up boot (kWarmupSeconds + 60 s slack), five deterministic unpaced boots (kDeterministicBootSeconds each) and
  # one paced 60 s boot (+ 60 s slack), each with run()'s 5 s extra wait (integration/test_lockstep.cpp; plan Task 8
  # Step 1 has the arithmetic and the measured numbers).
  add_test(NAME integration_lockstep COMMAND jsrf_integration_tests --test-case=lockstep:*)
  set_tests_properties(integration_lockstep PROPERTIES TIMEOUT <Step 1's number> RESOURCE_LOCK jsrf_boot)
```

Create `tests/integration/test_lockstep.cpp` (fill in the three constants from Step 1):

```cpp
// Spec M4b §1 criteria 1, 2, 3 and 5 (§5, integration_lockstep). From one warm --userdata snapshot (made by this test's
// first boot; amendment A10: every run starts from its own copy), three deterministic unpaced runs of
// tests/integration/inputs/new_game.txt write identical hash logs to frame 4000; a recording made by the first and
// played back gives the same log; a run compared with the first, with one dword poked at frame 3000, stops there with
// exit code 3 naming the frame, tick and region, and tools/lockstep_diff.py names the poked address; and a paced
// deterministic run keeps the title's pacing. Needs JSRF_XBE. Run it on an otherwise idle machine (criterion 5).
#include <doctest/doctest.h>
#include <windows.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

#include "integration_helpers.h"
#include "lockstep/hash_log.h"
#include "lockstep/zcache.h"

namespace fs = std::filesystem;
using namespace integration;

namespace {

// Criterion 1: frames 1 to 4000 must agree.
constexpr uint64_t kCompareFrames = 4000;
// Virtual seconds per deterministic run (plan Task 8 Step 1: <frames> frames in 75 virtual s, Task 6 Step 10).
constexpr unsigned kRunForVirtualSeconds = 75;
// Host seconds before a deterministic unpaced run counts as hung: twice the slowest measured (Task 7 Step 10: <n> s).
constexpr unsigned kDeterministicBootSeconds = 0;   // Step 1 sets it; 0 fails the static_assert below on purpose
static_assert(kDeterministicBootSeconds > 0, "set kDeterministicBootSeconds from plan Task 8 Step 1");
// The warm-up boot's length (survey §8.4: the boot-time Z: copy's last file plus 10 s).
constexpr unsigned kWarmupSeconds = 0;   // Step 1 sets it
static_assert(kWarmupSeconds > 0, "set kWarmupSeconds from survey section 8.4");
// Criterion 3's planted change: RNG1's seed (survey §4.1), a dword of game_globals.
constexpr uint64_t kPokeFrame = 3000;
constexpr uint32_t kPokeAddress = 0x0022E58C;
constexpr uint32_t kPokeValue = 0x12345678;

fs::path script_path(const char* name) {
    return fs::path(JSRF_SOURCE_DIR) / "tests" / "integration" / "inputs" / name;
}

std::wstring quoted(const fs::path& p) {
    return L"\"" + p.wstring() + L"\"";
}

// The snapshot every deterministic run copies, made once by a normal boot that fills the Z: cache, and deleted when
// the test binary ends.
struct WarmSnapshot {
    fs::path folder;
    ~WarmSnapshot() {
        std::error_code ec;
        if (!folder.empty()) fs::remove_all(folder, ec);
    }
};
WarmSnapshot g_snapshot;

const fs::path& warm_snapshot(const std::string& xbe) {
    if (!g_snapshot.folder.empty()) return g_snapshot.folder;
    const fs::path folder = unique_temp_path("jsrf_lockstep_warm");
    const fs::path log = unique_temp_path("jsrf_lockstep_warmup").replace_extension(".log");
    std::error_code ec;
    fs::remove_all(folder, ec);
    const std::wstring cmd = quoted(JSRF_HOST_EXE) + L" --xbe " + quoted(xbe) + L" --userdata " + quoted(folder) +
                             L" --hidden-window --run-for " + std::to_wstring(kWarmupSeconds) + L" --input-script " +
                             quoted(script_path("new_game.txt")) + L" --log " + quoted(log);
    const DWORD code = run(cmd, (kWarmupSeconds + 60) * 1000);
    REQUIRE_MESSAGE(code == 0, "the warm-up boot exited with ", code, "; its log: ", log.string());
    REQUIRE_MESSAGE(host::lockstep::zcache_warm(folder), "the warm-up boot left no warm Z: cache in ", folder.string());
    fs::remove(log, ec);
    g_snapshot.folder = folder;
    return g_snapshot.folder;
}

struct DeterministicRun {
    DWORD code = 0;
    fs::path log, hashes;
    std::string log_text;
    std::vector<LogLine> lines;
    double host_seconds = 0;
};

// One deterministic run from a fresh copy of the warm snapshot (amendment A10), --hidden-window, --run-for in virtual
// seconds, with `options`. A hash log is written unless `hash_log` is false (criterion 5 measures pacing without it).
DeterministicRun deterministic_run(const std::string& xbe, const std::string& name, const std::wstring& options,
                                   bool paced = false, bool hash_log = true, unsigned run_for = kRunForVirtualSeconds) {
    DeterministicRun r;
    const fs::path userdata = unique_temp_path(name + "_ud");
    std::error_code ec;
    fs::remove_all(userdata, ec);
    fs::copy(warm_snapshot(xbe), userdata, fs::copy_options::recursive);
    r.log = unique_temp_path(name).replace_extension(".log");
    r.hashes = unique_temp_path(name + "_hashes").replace_extension(".txt");
    fs::remove(r.log, ec);
    fs::remove(r.hashes, ec);
    std::wstring cmd = quoted(JSRF_HOST_EXE) + L" --xbe " + quoted(xbe) + L" --userdata " + quoted(userdata) +
                       L" --hidden-window --deterministic " + (paced ? L"" : L"--unpaced ") + L"--run-for " +
                       std::to_wstring(run_for) + L" " + options + L" --log " + quoted(r.log);
    if (hash_log) cmd += L" --hash-log " + quoted(r.hashes);
    const auto start = std::chrono::steady_clock::now();
    const unsigned timeout_s = paced ? run_for + 60 : kDeterministicBootSeconds;
    r.code = run(cmd, timeout_s * 1000);
    r.host_seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    r.log_text = read_all(r.log);
    r.lines = parse_log(r.log_text);
    fs::remove_all(userdata, ec);
    MESSAGE(name, ": exit ", r.code, " after ", r.host_seconds, " s of host time");
    return r;
}

// What every deterministic run must show (criteria 1 and 2): the mode line, a warm cache, no trap, crash or lockstep
// stop, and (for the runs to the garage) the stage marker and the end by --run-for.
bool check_run(const DeterministicRun& r, const char* mode_line, bool to_the_garage, DWORD expected_code = 0) {
    bool run_ok = true;
    INFO("log: ", r.log.string());
    CHECK_RUN(r.code == expected_code, "exit code ", r.code, ", expected ", expected_code);
    CHECK_RUN(r.log_text.find(mode_line) != std::string::npos, "no `", mode_line, "` line");
    CHECK_RUN(r.log_text.find("lockstep: cold Z: cache") == std::string::npos, "the run saw a cold Z: cache");
    for (const LogLine& l : r.lines) {
        CHECK_RUN(l.text.rfind("TRAP ", 0) != 0, "the game trapped: ", l.text);
        CHECK_RUN(l.text.find("CRASH") == std::string::npos, "the host reported a crash: ", l.text);
        CHECK_RUN(l.text.find("lockstep: token held") == std::string::npos, "the watchdog stopped the run: ", l.text);
        CHECK_RUN(l.text.find("lockstep: deadlock") == std::string::npos, "the run deadlocked: ", l.text);
    }
    if (to_the_garage) {
        std::string why;
        CHECK_RUN(stage_entered(r.lines, why), why);
        CHECK_RUN(r.log_text.find("run-for elapsed") != std::string::npos, "no `run-for elapsed` line");
    }
    return run_ok;
}

host::lockstep::HashLog read_hash_log(const fs::path& file) {
    std::string err;
    std::optional<host::lockstep::HashLog> log = host::lockstep::parse_hash_log(read_all(file), err);
    REQUIRE_MESSAGE(log, file.string(), ": ", err);
    return *log;
}

// The first of frames 1..kCompareFrames where `b` differs from `a` (its number and the regions that differ), or "".
std::string first_mismatch(const host::lockstep::HashLog& a, const host::lockstep::HashLog& b) {
    if (a.frames.size() < kCompareFrames || b.frames.size() < kCompareFrames)
        return "a log ends before frame 4000 (" + std::to_string(a.frames.size()) + " and " +
               std::to_string(b.frames.size()) + " frames)";
    for (size_t i = 0; i < kCompareFrames; ++i) {
        const host::lockstep::FrameRecord& x = a.frames[i];
        const host::lockstep::FrameRecord& y = b.frames[i];
        if (x.frame != y.frame) return "frame numbers differ at line " + std::to_string(i + 3);
        std::string regions;
        for (size_t k = 0; k < x.hashes.size() && k < y.hashes.size(); ++k) {
            if (x.hashes[k].hash != y.hashes[k].hash) regions += " " + x.hashes[k].region;
        }
        if (!regions.empty() || x.tick != y.tick)
            return "frame " + std::to_string(x.frame) + " (ticks " + std::to_string(x.tick) + " and " +
                   std::to_string(y.tick) + "):" + regions;
    }
    return "";
}

// Runs tools/lockstep_diff.py on two dump folders and returns (exit code, first output line).
std::pair<int, std::string> lockstep_diff(const fs::path& a, const fs::path& b) {
    const fs::path tool = fs::path(JSRF_SOURCE_DIR) / "tools" / "lockstep_diff.py";
    // _wpopen runs the line through cmd.exe, which strips one pair of outer quotes: hence the extra pair.
    const std::wstring cmd = L"\"" + quoted(JSRF_PYTHON) + L" " + quoted(tool) + L" " + quoted(a) + L" " + quoted(b) + L"\"";
    FILE* pipe = _wpopen(cmd.c_str(), L"rt");
    REQUIRE(pipe != nullptr);
    char buffer[512] = {};
    std::string first;
    if (std::fgets(buffer, sizeof buffer, pipe)) first = trim(buffer);
    while (std::fgets(buffer, sizeof buffer, pipe)) {
    }
    return {_pclose(pipe), first};
}

}  // namespace

TEST_CASE("lockstep: deterministic runs agree to frame 4000, a recording replays identically, and a planted change is "
          "found (spec M4b criteria 1, 2, 3)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const std::wstring script = L"--input-script " + quoted(script_path("new_game.txt"));
    const fs::path recording = unique_temp_path("jsrf_lockstep_recording").replace_extension(".txt");
    const fs::path dump_b = unique_temp_path("jsrf_lockstep_dump_b");
    const fs::path dump_e = unique_temp_path("jsrf_lockstep_dump_e");
    std::error_code ec;
    for (const fs::path& folder : {dump_b, dump_e}) {
        fs::remove_all(folder, ec);
        fs::create_directories(folder);
    }

    // Criterion 1: three runs (A also records, B also dumps frame 3000 for criterion 3).
    const DeterministicRun a = deterministic_run(xbe, "jsrf_lockstep_a", script + L" --record " + quoted(recording));
    const DeterministicRun b = deterministic_run(
        xbe, "jsrf_lockstep_b",
        script + L" --dump-frame " + std::to_wstring(kPokeFrame) + L" --dump-dir " + quoted(dump_b));
    const DeterministicRun c = deterministic_run(xbe, "jsrf_lockstep_c", script);
    bool ok = check_run(a, "lockstep: deterministic mode, unpaced", true);
    ok = check_run(b, "lockstep: deterministic mode, unpaced", true) && ok;
    ok = check_run(c, "lockstep: deterministic mode, unpaced", true) && ok;
    const host::lockstep::HashLog log_a = read_hash_log(a.hashes);
    CHECK(log_a.header.deterministic);
    CHECK(log_a.header.zcache_warm);
    CHECK(log_a.header.arena_base == 0x10000000u);
    const std::string ab = first_mismatch(log_a, read_hash_log(b.hashes));
    const std::string ac = first_mismatch(log_a, read_hash_log(c.hashes));
    CHECK_MESSAGE(ab.empty(), "runs A and B differ at ", ab);
    CHECK_MESSAGE(ac.empty(), "runs A and C differ at ", ac);
    ok = ok && ab.empty() && ac.empty();

    // Criterion 2: the recording replays to the same hash log.
    const std::string recorded = read_all(recording);
    CHECK(recorded.rfind("# jsrf-lockstep 1\n", 0) == 0);   // amendment A9
    const DeterministicRun d = deterministic_run(xbe, "jsrf_lockstep_replay", L"--input-script " + quoted(recording));
    ok = check_run(d, "lockstep: deterministic mode, unpaced", true) && ok;
    const std::string ad = first_mismatch(log_a, read_hash_log(d.hashes));
    CHECK_MESSAGE(ad.empty(), "the replay differs from run A at ", ad);
    ok = ok && ad.empty();

    // Criterion 3: compared with A, with RNG1's seed poked at frame 3000 (and that frame dumped).
    char poke[64];
    std::snprintf(poke, sizeof poke, "0x%08X=0x%08X@%llu", kPokeAddress, kPokeValue,
                  static_cast<unsigned long long>(kPokeFrame));
    const DeterministicRun e = deterministic_run(
        xbe, "jsrf_lockstep_poke",
        script + L" --hash-compare " + quoted(a.hashes) + L" --poke " + fs::path(poke).wstring() + L" --dump-frame " +
            std::to_wstring(kPokeFrame) + L" --dump-dir " + quoted(dump_e),
        /*paced=*/false, /*hash_log=*/false);
    ok = check_run(e, "lockstep: deterministic mode, unpaced", false, /*expected_code=*/3) && ok;
    REQUIRE(log_a.frames.size() >= kPokeFrame);
    const std::string expected_line = "lockstep: diverged at frame " + std::to_string(kPokeFrame) + " (tick " +
                                      std::to_string(log_a.frames[kPokeFrame - 1].tick) + ") in game_globals";
    CHECK_MESSAGE(e.log_text.find(expected_line) != std::string::npos, "no `", expected_line, "` line");
    ok = ok && e.log_text.find(expected_line) != std::string::npos;
    // B's dump holds the unpoked value at the poked address.
    const std::string globals = read_all(dump_b / "game_globals.bin");
    const uint32_t offset = kPokeAddress - 0x001EB760;   // inside game_globals.bin
    REQUIRE(globals.size() >= offset + 4);
    uint32_t original = 0;
    std::memcpy(&original, globals.data() + offset, 4);
    char diff_line[160];
    std::snprintf(diff_line, sizeof diff_line, "first difference at 0x%08X (game_globals +0x%X): 0x%08X vs 0x%08X",
                  kPokeAddress, offset, original, kPokeValue);
    const auto [diff_code, diff_output] = lockstep_diff(dump_b, dump_e);
    CHECK(diff_code == 1);
    CHECK(diff_output == diff_line);
    ok = ok && diff_code == 1 && diff_output == diff_line;

    // A passing run leaves nothing behind; a failing one keeps its logs and names them.
    for (const DeterministicRun* r : {&a, &b, &c, &d, &e}) {
        if (ok) {
            fs::remove(r->log, ec);
            fs::remove(r->hashes, ec);
        } else {
            MESSAGE("kept: ", r->log.string(), " and ", r->hashes.string());
        }
    }
    if (ok) {
        fs::remove(recording, ec);
        fs::remove_all(dump_b, ec);   // dumps hold game memory: never kept in the repository, and not left in temp either
        fs::remove_all(dump_e, ec);
    }
}

TEST_CASE("lockstep: a paced deterministic run keeps the title's pacing (spec M4b criterion 5)") {
    const std::string xbe = xbe_from_env();
    if (xbe.empty()) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    // The M3b title run: an empty script, 60 s, no hash log (criterion 5 is about pacing alone).
    const DeterministicRun r =
        deterministic_run(xbe, "jsrf_lockstep_paced", L"--input-script " + quoted(script_path("none.txt")),
                          /*paced=*/true, /*hash_log=*/false, /*run_for=*/60);
    bool ok = check_run(r, "lockstep: deterministic mode, paced", false);
    uint64_t title_ms = 0;
    for (const LogLine& l : r.lines) {
        const std::string path = title_open(l.text);
        if (!path.empty() && is_title_file(path)) {
            title_ms = l.ms;
            break;
        }
    }
    CHECK_MESSAGE(title_ms != 0, "no Title*.dat open in the log");
    ok = ok && title_ms != 0;
    const int lines = check_title_pacing(r.lines, title_ms, ok);
    CHECK_MESSAGE(lines > 0, "no pacing line after the title open");
    ok = ok && lines > 0;
    std::error_code ec;
    if (ok) fs::remove(r.log, ec);
    else MESSAGE("kept: ", r.log.string());
}
```

Before Step 4, replace the two `= 0` constants with Step 1's numbers (the `static_assert`s keep them from being forgotten) and the TIMEOUT placeholder in `tests/CMakeLists.txt` with Step 1's sum.

- [ ] **Step 4: See the checks bite, then run the test**

Build `win-x86-debug` with `-Xbe` and `-NoTest`. First make two checks fail on purpose, to see they can: (1) temporarily change `kPokeValue`'s expected text in `diff_line` (for example `0x%08X vs 0x%08X` with `kPokeValue + 1`): the case must fail on `diff_output == diff_line`; (2) temporarily pass `--hash-compare` a copy of A's log with one hash digit of frame 2000 changed: the poke run must stop at frame 2000 instead, failing `expected_line`. Revert both. Then:

```powershell
ctest --test-dir "C:\Users\jaylo\JSRF Decompilation\build\win-x86-debug" -R integration_lockstep --output-on-failure
```

Expected: both cases pass, and the MESSAGE lines give each run's host time (record them for the commit message and README).

If criterion 1 fails (the three runs differ), that is the milestone's actual work, not a test problem (risk M4b-R5: "fix the source of nondeterminism, never exclude game-logic memory to hide it"). Find the first differing frame and region in the message, run two deterministic runs with `--dump-frame <that frame> --dump-dir <folder>`, and `python tools/lockstep_diff.py` them; look the address up (`symbols/functions.csv`, Ghidra read-only: `get_xrefs_to` on the address) and record the finding in survey §10 before changing code. Expected suspects, in order: guest stack addresses in hashed memory (M4b-R2: the dword lies in 0x00xxxxxx-0x7FFFFFFF outside the arena and the XBE, and differs by a multiple of the stack size), a host-side order that leaks into guest memory (M4b-R5), a time source missed (survey §9.3). A fix is its own commit in this task, with a test where one can be written, and it is reported to the controller.

- [ ] **Step 5: The widening attempt (spec M4b-D8)**

With criterion 1 passing, change `kGameGlobalsEnd` in `host/lockstep/regions.h` to `0x0027E074` (0x92914 bytes; the hasher zero-pads the last word) and rerun `integration_lockstep`. The unit test `the frame regions follow spec M4b-D8` checks the region's size: update it to `0x92914` for the attempt.
- If the test passes: keep the widening; the regions.h comment and the unit test say so; M4b-D8 in the spec: "Widened to 0x1EB760–0x27E074 (§7 item 8, plan Task 8): the three runs agree with CRI's, D3D's and DSOUND's globals included."
- If it fails: revert `kGameGlobalsEnd` (and the unit test) to `0x0025B760`, and record in survey §10 the first differing frame, the address `lockstep_diff.py` names (from two deterministic dumps at that frame, as in Step 4) and the owner of that address; M4b-D8: "The widening was tried (§7 item 8, plan Task 8) and does not hold yet: survey §10."

Either way, M4b-D8's "Once criterion 1 holds, Task 7 tries widening" becomes "... §7 item 8 (plan Task 8) tries widening" (pre-flight P13). The frame-dump unit test builds its expected `map.txt` line from the constants (pre-flight P4), so only `test_lockstep_hash.cpp`'s size checks change with the widening.

- [ ] **Step 6: Survey §10 and the spec**

Survey §10 "Lockstep results": the host times of the deterministic runs (unpaced, hash-logged; paced), the number of frames per run, the first-frame and frame-4000 ticks, the heap size the hash covered at frame 4000 (the size of A's `heap.bin`-equivalent: sum of the `heap` runs, from B's dump map at frame 3000), the widening's outcome, and every nondeterminism found and fixed in Step 4. M4b spec: amendment A10 into §5.

- [ ] **Step 7: Both presets, commit**

Both presets in full (`win-x86-debug` with `-Xbe` now runs `integration`, `integration_input` and `integration_lockstep`, one at a time through `RESOURCE_LOCK`).

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add tests/integration/test_lockstep.cpp tests/integration/integration_helpers.h tests/integration/test_input.cpp tests/CMakeLists.txt CMakeLists.txt host/lockstep/regions.h tests/host/test_lockstep_hash.cpp docs/superpowers/notes/2026-10-05-m4b-survey.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "integration_lockstep (M4b criteria 1, 2, 3, 5): three deterministic runs and a replay agree to frame 4000, a poke is reported at its frame, region and address, and paced deterministic play keeps 59.94 fps" -m "Runs start from fresh copies of a warm snapshot the test makes (amendment A10). Widening of game_globals to 0x27E074: <kept | not yet, survey section 10>. Host times: <...>." -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

(Add `host/lockstep/regions.h` and `tests/host/test_lockstep_hash.cpp` only if the widening was kept.)

---

### Task 9: Documentation

Spec §1 criterion 7, §7 item 9; AGENTS rules 4 and 6.

**Files:**
- Modify: `README.md`, `AGENTS.md`, `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (umbrella status: §10's lockstep row, §11 M4), `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md` (status, the amendments check)

**Interfaces:**
- Consumes: every earlier task's log lines, options and measured numbers (survey §8, §10).
- Produces: documentation only.

- [ ] **Step 1: README**

Check, and complete where Tasks 3, 6 and 7 left gaps:
- The milestone status paragraph: M4b done: deterministic runs (`--deterministic`, `--unpaced`), per-frame hash logs, comparison, the developer options, `tools/lockstep_diff.py`; what is next (M4c: the save round trip).
- Options table: `--deterministic`, `--unpaced`, `--hash-log`, `--hash-compare`; the developer section: `--poke`, `--dump-frame`/`--dump-dir`, `lockstep_diff.py` usage and output.
- Exit codes: `3` (diverged), `4` (lockstep hang or deadlock), and `1`'s new reasons (no 512 MB for the arena; `--deterministic` without the fixed arena; a `--hash-compare` reference that is malformed or has a different header).
- Log lines a user relies on: `arena: ...`, `lockstep: deterministic mode, ...`, `lockstep: cold Z: cache, this run is not comparable`, `lockstep: diverged at frame ...`, `lockstep: token held ...`, `lockstep: deadlock ...`.
- The warm-cache requirement and how to get a warm cache (a normal boot of survey §8.4's length).
- Tests table: `arena_fixed_base`, `lockstep_diff`, `integration_lockstep` (what it checks, how long it takes from survey §10, that it needs an idle machine for criterion 5), and `integration` now excluding `lockstep:*`.
- Repository layout: `host/lockstep/` (glue, watchdog, hasher, hash log, poke, dump), `tools/lockstep_diff.py`, `symbols/game_patches.csv`.

- [ ] **Step 2: AGENTS.md**

- Repository layout: `host/` line gains "lockstep (deterministic-mode glue, watchdog, frame hashes)"; `symbols/` line gains `game_patches.csv` (hand-written, like `redirect_overrides.csv`); `tools/` gains `lockstep_diff.py`.
- Kernel rules, a new "Deterministic mode (M4b; spec `docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md`)" block:
  - Every deterministic behaviour is behind `k.clock` / `k.token` (or the host's `o.deterministic`) at its call site; normal mode keeps its code paths.
  - The run token is guarded by the dispatcher lock; a `_locked` token function that runs timers, DPCs or pacing lets go of it first (lock order dispatch → timer queue → dispatcher). Never yield the token (`preempt_point`) while holding any host lock; `complete_io` therefore calls `set_event_by_handle`, not `NtSetEvent`.
  - Only guest threads the kernel starts take part; adopted host threads stay outside and must not drive a deterministic run.
  - Only the holder's clock reads step the clock (1 µs); the kernel's own reads never do.
  - A guest spin with no kernel call hangs the token: the watchdog names it; the fix is a game patch in `symbols/game_patches.csv` with a survey row and a spec amendment, never a timeout.
  - Every address the kernel hands out comes from the guest arena (`libs/xkrnl/src/arena.h`), and memory queries answer from its bookkeeping.
- Verified binary facts table: rows for the guest arena (`0x10000000`, 512 MB, pool at offset 0), the deterministic epoch (2001-11-15, `126502560000000000`), the game object pointer `0x0022FCE0` and tick `+0x87E0`, the CRI glue sites (`0x0013B0A0`, `0x0013B0E0`, `0x0013B110`, `0x0015FA10`; survey §9.1).
- The "Implementing ..." workflow: a game-code patch row (address, name, leading bytes, reason) is validated by `validate_symbols.py`.

- [ ] **Step 3: The specs**

- M4b spec: Status "Implemented" with the date; walk the amendments table A1–A13 and confirm each is in the spec text (they were applied by Tasks 2–8; add any that is missing); criterion 7's README items are present.
- Umbrella spec: §10's lockstep row and §11's M4 entry say M4b is done (deterministic mode, hash logs) and M4c (saves) is next.

- [ ] **Step 4: Build, check, commit**

Both presets in full. `git diff --stat` shows only the four documents.

```bash
cd "/c/Users/jaylo/JSRF Decompilation"
git add README.md AGENTS.md docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md docs/superpowers/specs/2026-10-05-m4b-lockstep-design.md
git -c user.email="jaylon@kobo.io" commit -m "Document M4b: README options, exit codes 3 and 4, lockstep tools and tests; AGENTS deterministic-mode rules and facts; spec status" -m "Co-Authored-By: <the model that wrote the change> <its vendor's no-reply address>"
```

---

## Self-review (done while writing; kept for the reviewer)

**Spec coverage.**
- §1 criterion 1 (three runs agree to frame 4000, stage marker, no TRAP/CRASH): Task 8 test case 1. Criterion 2 (record and replay): Task 8 case 1 (run A records, run D replays). Criterion 3 (exit 3, the line, `--dump-frame`, `lockstep_diff.py`, `--poke`): Task 7 (code, unit tests), Task 8 case 1 (run E, the diff). Criterion 4 (normal mode unchanged, arena on): every task runs `integration` and `integration_input`; Task 3 makes the arena always on. Criterion 5 (paced title pacing): Task 8 case 2. Criterion 6 (unit tests: arena and its answers — Task 3; virtual clock — Task 4; run token ordering, wake-ups, timeouts, priorities, self-suspend, exit — Task 5; glue byte checks — Task 6; hasher, hash log writer and comparer — Task 7; `lockstep_diff.py` — Task 7's Python unittest). Criterion 7 (warning-free, README with the options, exit codes 3 and 4, warm cache): every task's build; Tasks 3, 6, 7, 9.
- D1 (split): nothing to build. D2: Task 3 (plus the refusal in Task 6). D3: Tasks 4 (`Config`), 6 (options, `--run-for` in virtual time). D4: Task 4 (T1–T11), Task 5 (the clock's moves). D5: Task 5. D6: Tasks 2, 6. D7: Task 5's I/O test (no `STATUS_PENDING`, APC to the issuer). D8: Tasks 2 (exclusions), 7 (regions, hash in Swap), 8 (widening). D9: Task 7 (header, cold-cache line, refusal), Task 1 (warm-cache fact). D10: Task 5 (progress), Task 6 (watchdog). D11: Task 7.
- §4.1 file list: `xplat_vm_reserve_fixed` (Task 3); `xplat_vm_commit`/`decommit` already exist and the arena uses them; `arena.{h,cpp}`, `virtual_clock.{h,cpp}`, `run_token.{h,cpp}`, `KernelConfig` flag (`Config::deterministic`), `xapi/src/time.cpp`, `host/lockstep/` (hasher, hash_log, frame_dump, cri_glue, poke, plus header, regions, zcache, watchdog, game_patches, frame_lockstep for one responsibility each), `host/cli`, `host/boot.cpp`.
- §6 risks: R1 (watchdog, Task 6 Step 10's instruction), R2 (Task 8 Step 4's first suspect), R3 (`arena_fixed_base` probe, fallback), R4 (accepted), R5 (Task 8 Step 4).

**Placeholder scan.** The only values left open are measured ones, each with its formula and source: Task 8's three constants and the TIMEOUT (guarded by `static_assert`s), commit-message measurements, and survey §8.4's marker (ruling R14 gives the default).

**Type consistency.** `GuestArenaRange`, `MemoryRun`, `LockstepProgress` (kernel.h) are used with the same fields in Tasks 3, 5, 6, 7; `RunToken`'s methods in Task 5 Step 3 match their call sites in Steps 4–6; `CriGlueServices`, `GameReplacement`, `GamePatchSym` match between Task 6's header, source and tests; `Hasher`, `ZeroedRange`, `Region`, `GuestRun`, `GuestRange`, `GuestBytes`, `LockstepHeader`, `FrameRecord`, `HashComparer::Verdict`, `Poke`, `LockstepOptions`, `LockstepEnv` match across Task 7's files and tests and Task 8's use; `KernelFixture(hooks, deterministic)` is the same in Tasks 4 and 5.
