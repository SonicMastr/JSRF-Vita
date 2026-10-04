# M2: Kernel + XAPI Boot Path — Design

- **Date:** 2026-10-01
- **Status:** Implemented (plan docs/superpowers/plans/2026-10-01-m2-kernel-xapi-boot.md; trap loop record in docs/superpowers/notes/2026-10-01-m2-trap-loop.md)
- **Parent spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md` (the umbrella design). This document details milestone M2 (§11) and amends decision D4 (§3) and §7.3.
- **Starting point:** M0 and M1 are merged. `jsrf.exe` boots the real XBE to its first trap, `TRAP xdk CreateThread (0x00147F53) called from 0x00148064`. Carry-over items are in `docs/superpowers/notes/2026-10-01-m0-m1-carryover.md`.

---

## 1. Goal and exit criteria

**Goal:** get JSRF's original startup code all the way to `Direct3D_CreateDevice`, with real threads, real file I/O (the disc device is the user's extracted disc folder; the title's save folders and the utility drive are really created on the emulated hard disk), real memory and real synchronization. The first read of a disc file happens after `Direct3D_CreateDevice`, so it belongs to M3 (criterion 2).

**Exit criteria** (all must hold):
1. **Frontier.** `jsrf.exe --xbe <default.xbe>` stops at `TRAP xdk Direct3D_CreateDevice (0x0018E460) called from …`, deterministically on 5 consecutive runs. This is the integration test's new golden line.
   - *Amendment (trap loop, final ruling).* The game calls a few D3D8 functions before `Direct3D_CreateDevice` (the first is `FUN_00199820` at `0x00199820`, called from `0x0015540E`). Each one that Ghidra shows to be hardware-free (no GPU MMIO at `0xFD000000+`, no push-buffer writes, no state that only exists after `CreateDevice`, no calls to XDK functions that would trap; kernel imports are fine and are implemented as usual) runs natively: it gets a `redirect=no` row in `symbols/redirect_overrides.csv` whose `reason` cites the Ghidra evidence, and `gap_notes.md` lists it. M3 replaces them with the real D3D8 library. If a D3D8 function before `CreateDevice` is not hardware-free, or more than 8 overrides would be needed, that function's trap becomes the M2 frontier instead.
2. **Disc device and title mounts.** XAPI maps `D:` to `\Device\CdRom0` (`IoCreateSymbolicLink "\??\D:" -> "\Device\CdRom0"` succeeds at `0x0014AE77`), and `\Device\CdRom0` resolves to an existing `--data` folder: the host refuses to start (exit code 1) when the `--data` folder does not exist, and the kernel's path resolution through the link into `<data>\Media\...` and a real read are unit-tested (`tests/xkrnl/test_files.cpp`). The same startup also mounts `T:`, `U:` (the title's save folders) and `Z:` (the utility drive) on the hard disk, which needs real file I/O under `--userdata`; the integration test checks those four link lines. *Amendment (trap loop, final ruling).* The original wording asked for a read under `D:\Media` before the frontier. There is none, and none can happen: Ghidra shows the app constructor `FUN_00012210` (call at `0x0001227B`) calls `FUN_0005F350`, which creates the device (`FUN_0005F2C0`, called at `0x0005F3FC`; it builds an object with vtable `0x001E0F00` and calls slot 6, the code at `0x00155380`, which calls `FUN_00156AB0` and so `Direct3D_CreateDevice`) and only afterwards pushes `D:\Media\Font\TNRoman.bin` (at `0x0005F426`, the string's only reference). The boot log agrees: there is no `D:\Media` open before the frontier. So the first `D:\Media` read is M3's. (The code at `0x00155380` is not a function in Ghidra or `functions.csv`; it is reached only through the vtable, which is why earlier trap lines print the caller as a bare address.)
3. **No crash, no unexpected trap.** No `CRASH` block, and no trap other than the frontier.
4. **Unit tests.** Every implemented kernel function has a unit test using Xbox-layout structures.
5. **Builds and docs.** All presets build warning-free and all tests pass. `README.md` describes the new behavior (AGENTS.md rule 6).

**Out of scope:**
- D3D, DSOUND and XGRAPHC. They keep trapping (M3, M6), except the hardware-free D3D8 functions the game calls before `Direct3D_CreateDevice`, which run natively (criterion 1).
- Real input and memory units (M4).
- Deterministic replay time (M4).
- Decompiling any XAPI or game code.
- Non-Windows `xplat` backends.

## 2. Decisions

| # | Decision | Rationale |
|---|---|---|
| M2-D1 | **Native XAPI on a faithful kernel.** Original XAPI code runs natively. We implement the Xbox kernel functions it uses, with Xbox-exact structures and semantics. Only hardware-facing XAPI (the XPP section) is replaced. XAPI is decompiled later like game code, verified with the same A/B and lockstep testing. | Far fewer functions to write than hand-writing XAPI. Xbox-exact behavior comes for free. It fits the per-thread fake KPCR. Once XAPI is decompiled, `xkrnl` + `xplat` becomes the single platform boundary for every port. **Amends umbrella D4 and §7.3.** |
| M2-D2 | **`redirect=yes` means "may be redirected".** The host applies a per-library policy and a replacement registry (§5). | Native XAPI needs most XAPI entry points left unpatched. |
| M2-D3 | **The XBE header really lives at VA `0x10000`.** After Windows loads `jsrf.exe`, the host turns its own PE-header page into a hybrid: the XBE header, plus `"MZ"`, `e_lfanew` and a copy of the NT headers (§3.2). | Native XAPI follows pointers starting at `[0x10118]` (certificate at `0x10178`, section headers at `0x10348`). A copy elsewhere can't serve those pointer chains. Windows does not read our PE header only at load time: exception dispatch validates SEH handlers through it, thread creation reads the stack sizes from the optional header, and per-thread TLS setup reads the TLS directory. A plain overwrite crashed the first exception (spike, §8 task 3), so the page keeps a valid PE header alongside the XBE header. |
| M2-D4 | **I/O completes synchronously.** `Nt{Read,Write}File` finish before returning. They fill `IO_STATUS_BLOCK`, signal the event, and queue the APC if one was given. `STATUS_PENDING` is never returned. | Simple and deterministic. Revisit only if a trap or hang shows a dependency. |
| M2-D5 | **`xplat` is SDL3 first, with small per-OS backends** for what SDL3 doesn't cover: virtual memory, setting a file's size, ending a thread from inside code that never returns. (Precise sleeps turned out to be covered by SDL3's SDL_DelayPrecise.) | User decision (SDL3). SDL3 has no virtual-memory API. |
| M2-D6 | **Trap-driven completion.** A fixed set of foundation tasks implements the kernel families the boot path obviously needs (§8). After that, a trap loop implements whatever the next trap names, one TDD cycle per function, until the frontier is `Direct3D_CreateDevice`. | Ghidra can't follow the boot path statically: `main` (`0x0006F9E0`) reaches D3D through virtual calls. |
| M2-D7 | **Inside implemented functions, unsupported flags or info classes return `STATUS_NOT_IMPLEMENTED`** and log one warning per (function, value). They don't trap. Unimplemented *functions* still trap. | Keeps missing behavior visible without trapping on every detail. |

## 3. Structural changes to the host

### 3.1 Process lifetime and exit
- **Runtime ownership.** `HostRuntime` (added in M1's final fix wave) also owns every guest thread's thread context (`detail::ThreadContext`), the kernel's object table, and the timer/DPC/tick threads.
- **Exit signal.** `boot()` no longer returns when the entry function returns. It waits on a process-exit signal, raised by any of:
  - `HalReturnToFirmware` or `HalInitiateShutdown`, including `XapiBootToDash` and `XLaunchNewImage` running natively and calling them;
  - every guest thread having exited;
  - a trap or crash, which still ends the process directly.
- **Exit codes.** On the signal, `jsrf.exe` exits with code 0, unless the guest requested a reboot or dashboard, which is code 0 plus a log line. Trap code `0x7A` and crash behavior are unchanged. `jsrf.exe` ends the process with `ExitProcess(0)` right after logging `guest stopped: <reason>` and flushing the log, instead of returning from `main()`: other guest threads may still be running, and a normal return would run the CRT's static destructors (closing the log among them) underneath them. A trap ends the process the same way.

### 3.2 XBE header at `0x10000` (M2-D3)
- **The copy (a hybrid page).** After layout checks and before patching, the host makes page `0x10000` writable and writes a page that is both the XBE header and a valid PE header for Windows, and leaves the page RW:
  - `0x000-0x001` is `"MZ"` instead of `"XB"`;
  - `0x002-0x03B` is XBE header bytes (the rest of the magic, then the RSA signature, which nothing in the running game reads);
  - `0x03C-0x03F` is `e_lfanew`, the offset of the NT headers copy below, instead of four signature bytes;
  - `0x040-0x987` is the XBE header (`size_of_headers` = `0x988` bytes), unchanged, so XAPI's reads at `0x10118`, `0x10124`, `0x10130-0x10138` and the section headers still work;
  - from `align8(size_of_headers)` is a copy of `jsrf.exe`'s original NT headers (`"PE\0\0"`, file header, optional header, section table);
  - the rest of the page is zero.
  The host refuses to boot if the original PE header is invalid, if the XBE header plus the NT copy do not fit in the page, or if a data directory of the original header points into the page.
- **`HostRuntime` keeps the original PE header bytes**, so diagnostics can still read them.
- **What the spike must prove** (any failure → stop and rule). Amendment: the first exception after a plain XBE-header overwrite crashed (Windows validates SEH handlers through the in-memory PE header), so the page keeps "MZ" and `e_lfanew` and a relocated copy of the NT headers.
  - a guest-style SEH frame (`fs:[0]` chain plus `___CxxFrameHandler`-style handler) still dispatches;
  - `MiniDumpWriteDump` still produces a loadable dump;
  - `thread_local` and Windows TLS still work in new threads;
  - `GetModuleHandle(nullptr)`, `GetModuleFileName` and `exe_dir()` still work;
  - `ImageNtHeader(base)` (DbgHelp) still finds the NT headers.
- **Fallback if the spike fails:** patch the absolute header reads, and relocate a copy of the header with rebased pointers.

### 3.3 Replacement registry and patch policy (M2-D2)
- **`host/patch/registry`**:
  - Holds entries `{ kind: Kernel(ordinal) | Xdk(name), target: host function pointer, callconv }`.
  - Each entry's calling convention is checked once in Ghidra (`RET n`, register use) when the entry is added, and stated in a comment beside the registration.
  - `xdk.csv` gets the resolved `callconv` for every XDK function that receives a registry entry.
- **Boot applies the policy as follows:**
  - **Kernel thunk slot:** the registered function if any, otherwise a trap stub. Data exports still point at host storage, now in the low-address pool (§4.4).
  - **XDK row with `redirect=yes`:**
    - registered: JMP to the implementation. The ABI is the same, so the caller's stack stays intact.
    - unregistered, library XAPILIB, not in the XPP section: **left untouched**, runs natively.
    - unregistered, in the XPP section or library D3D8 / DSOUND / XGRAPHC: trap.
- **`fs:` rewrites** skip only functions that are actually patched (registered or trapped), not every `redirect=yes` function. XAPI functions that now run natively, such as `GetLastError`, `SetLastError` and `0x00147FA7`, get their `fs:` sites rewritten.
- **Patch log.** Every patch goes into `HostRuntime`'s patch log, as in M1.
- **Startup line.** The boot log reports counts by policy outcome, replacing M1's single line:
  `patched N fs: sites; XDK: R registered, T trapped, V native; kernel: K implemented, U trapped`

### 3.4 Native-root rule, revisited
- The entry (`0x00148023`) and thread start (`0x00147FB4`) still run natively.
- `XapiInitProcess` and `XapiBootToDash` keep their `redirect=yes` overrides. Under the new policy that simply means they *may* be redirected; unregistered, they run natively.
- No override changes are needed. `gap_notes.md` gets a note explaining the new meaning.

## 4. The kernel (`libs/xkrnl`)

`xkrnl` is portable C++17 on top of `xplat`. The only x86-specific pieces are the SEH forwards in §4.6.
- Every function uses Xbox structure layouts exactly, from the XDK 4134 headers: `OBJECT_ATTRIBUTES`, `ANSI_STRING`, `IO_STATUS_BLOCK`, `LARGE_INTEGER`, `DISPATCHER_HEADER`, `KEVENT`, `KTIMER`, `KDPC`, `RTL_CRITICAL_SECTION`, `FILE_*_INFORMATION`.
- Each structure gets a `static_assert` on size and field offsets, with a comment citing the source.

### 4.1 Objects and handles
- **Header and body.** Objects are allocated as an Xbox `OBJECT_HEADER` (PointerCount, HandleCount, Type, Flags) followed by the body. Native XAPI's object calls (`ObReferenceObjectByHandle`, `ObfDereferenceObject`) work on the real layout.
- **Handle table.** Xbox-style handle values (multiples of 4) map to object pointers. Each handle holds a reference, and `NtClose` releases it.
- **Types.** Event, Thread, File and SymbolicLink. No import JSRF uses can create, initialize or release a semaphore or mutant, and timers exist only as guest-memory KTIMERs; devices are internal to the namespace (§4.5). Type identity is the address of the type object. `ExEventObjectType` and `PsThreadObjectType` are data exports pointing at host-owned type objects.
- **Thread object body** is the thread's fake KTHREAD from M1, followed by the ETHREAD fields at the offsets XAPI reads (`UniqueThread` at `+0x12C`).

### 4.2 Dispatcher: waits, signals, IRQL, DPCs, timers
- **Authoritative state** is the guest-visible `DISPATCHER_HEADER`, whether embedded in guest memory or in an object body. Code may read `SignalState` directly, so it's always kept up to date.
- **One global dispatcher lock** guards all signal-state changes and wait lists. Each waiting thread blocks on its own condition variable.
- **Waits:**
  - `KeWaitForSingleObject`, `NtWaitForSingleObject(Ex)`, `NtWaitForMultipleObjectsEx` (WaitAny / WaitAll, up to 64 objects).
  - Timeouts: a negative value is relative, a positive value is absolute (100 ns since 1601), 0 means poll, a null pointer means infinite.
  - Alertable waits deliver queued user APCs.
  - File objects are always signaled (M2-D4).
- **Objects and signals:**
  - **Events:** notification and synchronization variants.
  - **Thread objects:** signaled on exit.
  - **Signal calls:** `KeSetEvent`, `NtSetEvent`, `NtClearEvent` and `NtCreateEvent`; the rest as traps demand.
- **IRQL.** `KfRaiseIrql`, `KfLowerIrql` and `KeRaiseIrqlToDpcLevel` update the Irql byte at fake-KPCR `+0x24`. While a thread is at DISPATCH_LEVEL or above, it holds a **global recursive dispatch lock**. That reproduces the single-core Xbox guarantee that nothing else runs at DISPATCH level, which XAPI relies on as a lock.
- **DPCs and timers.** `KeInitializeDpc`, `KeInsertQueueDpc`, `KeRemoveQueueDpc`, `KeInitializeTimerEx`, `KeSetTimer` and `KeCancelTimer` run on one host **timer/DPC thread**. It has its own thread context (`detail::ThreadContext`, with the XBE's TLS layout like every guest thread) and calls guest DPC routines with the documented arguments. It idles at PASSIVE_LEVEL and raises to DISPATCH_LEVEL for each round of DPCs (see below).
  The DPC thread raises to DISPATCH_LEVEL before it takes DPCs off the queue (lock order: dispatch lock, then the timer-queue lock, then the dispatcher lock), so no DPC runs while another thread is at DISPATCH_LEVEL. Timers are one-shot: only KeSetTimerEx sets a period, and JSRF does not import it. KeSetTimer converts its due time with unsigned arithmetic, so an extreme value such as INT64_MIN becomes a due time about 29000 years away instead of wrapping to "already due". (XAPI's own INT64_MIN, the infinite sleep, goes to KeDelayExecutionThread, not KeSetTimer.) When a timer expires, its DPC gets the system time at expiry as SystemArgument1 (low dword) and SystemArgument2 (high dword), as NT does. DPCs are taken off the queue one at a time, so KeRemoveQueueDpc and KeInsertQueueDpc stay accurate for DPCs still waiting.
- **Hardware stays traps:** `KeConnectInterrupt`, `KeDisconnectInterrupt`, `KeInitializeInterrupt`, `HalGetInterruptVector`, `KeSynchronizeExecution`, `HalReadWritePCISpace`, `MmClaimGpuInstanceMemory`, `Av*` (except `AvSendTVEncoderOption`, §4.6). Only D3D, DSOUND and XPP reach them; the hardware-free D3D8 functions that run natively before `Direct3D_CreateDevice` (§1 criterion 1) reach only `AvSendTVEncoderOption`, and the rest is replaced.

### 4.3 Threads
- **Creating.** `PsCreateSystemThreadEx` creates a host thread through `xplat`, with stack = max(requested, host minimum `0x40000`). On the new thread:
  1. Set up the fake KPCR/KTHREAD with the **Xbox TLS layout**:
     - Allocate a zeroed TLS area of `TlsDataSize` bytes, with `KTHREAD.TlsData` = the area and the fake `StackBase` = area + `TlsDataSize`. That makes the CRT's `[StackBase + _tls_index*4]` land on the area's first dword.
     - The kernel does **not** copy the TLS template. XAPI's thread startup (`0x00147EBB`, verified in Ghidra) writes `TlsData+4` into the first dword and copies the template to `TlsData+4` itself.
     - The entry thread gets the same layout, with the same first-dword/template initialization done by the host, since no XAPI startup runs for it.
     - This replaces M1's separate `slots[]` array.
  2. Register the thread object, then call `SystemRoutine(StartRoutine, StartContext)` if `SystemRoutine` is non-null, otherwise `StartRoutine(StartContext)`. Both are `__stdcall`.
     - XAPI's `CreateThread` (`0x00147F53`) passes `0x00147EBB` as `SystemRoutine`, and the user routine plus `lpParameter` as `StartRoutine` / `StartContext`.
     - The default stack size comes from the XBE header field at `0x00010130`, which is more evidence for M2-D3.
     - `0x00147EBB` never returns: it ends the thread with `PsTerminateSystemThread`.
- **Exiting.** `PsTerminateSystemThread` and returning from the start routine both exit the thread, signal the thread object, and release its thread context (`detail::ThreadContext`). A thread that ends above PASSIVE_LEVEL is logged as an error and lowered first, so it cannot keep the dispatch lock.
- **Suspend and resume.** A thread created suspended waits at a start gate until NtResumeThread brings its suspend count to 0. Suspending a thread that is already running returns STATUS_NOT_IMPLEMENTED (M2-D7): SDL3 cannot stop another thread. *(Amended by M3a-R4: a thread may suspend itself, which sleeps it until NtResumeThread; suspending another running thread stays STATUS_NOT_IMPLEMENTED.)*
- **Priorities.** KeSetBasePriorityThread, KeQueryBasePriorityThread and KeSetDisableBoostThread keep their values in the kernel's thread context (the KTHREAD offsets are not modeled). A priority is applied to the host thread when it is set on the calling thread, or when a thread that has not started yet starts.
- **Thread ids.** UniqueThread, and the id PsCreateSystemThreadEx returns, are kernel-assigned multiples of 4 (the entry thread is 4), so they are the same on every run.
- **Ghidra cleanup.** Create and prefix the function at `0x00147EBB` (`xapi__FUN_00147EBB`, the thread startup that contains kpcr site `0x00147ECB`), record it in `gap_notes.md`, and re-export. Done in task 6.

### 4.4 Memory
- **Virtual memory.** `NtAllocateVirtualMemory`, `NtFreeVirtualMemory`, `NtProtectVirtualMemory` and `NtQueryVirtualMemory` map to `xplat` virtual memory, constrained below `0x80000000` (spec §6.1). The constraint is enforced and tested.
  - A range that is not entirely below `0x80000000` (or whose `base + size` wraps) returns `STATUS_INVALID_PARAMETER`.
  - `MEM_COMMIT` with a NULL base reserves and commits in one call, as NT does. The game's XAPI heap does this for large blocks (`0x00149E4A`).
  - `MEM_RELEASE` with a non-zero size releases part of an allocation, as NT allows; the game's realloc trims a block this way (`0x0014A2D6`). Windows cannot release part of a reservation, so those pages are decommitted and the address space stays reserved until the whole reservation is released (base at the allocation base, size 0). `MEM_DECOMMIT` with size 0 decommits from the base to the end of the reservation.
  - Memory owned by `MmAllocateContiguousMemory`/`MmAllocateSystemMemory` and the low-address pool is refused by `NtFreeVirtualMemory` (`STATUS_MEMORY_NOT_ALLOCATED`), because the kernel releases it itself.
  - Protections: the cache modifiers are dropped; `PAGE_GUARD` and `ZeroBits` above 1 return `STATUS_NOT_IMPLEMENTED` with a one-time warning (M2-D7); `AllocationProtect` in `NtQueryVirtualMemory` reports `PAGE_NOACCESS` for reserved memory because `xplat` reserves it that way.
- **Contiguous memory.** `MmAllocateContiguousMemory(Ex)` returns aligned allocations. `MmFreeContiguousMemory` frees them. `MmGetPhysicalAddress` is identity. `MmQueryAllocationSize` reads a side table. `MmLockUnlockBufferPages`, `MmLockUnlockPhysicalPage` and `MmPersistContiguousMemory` are no-ops. `Mm{Allocate,Free}SystemMemory` and `Mm{Set,Query}AddressProtect` map to virtual memory.
- **Pool.** `ExAllocatePool(WithTag)`, `ExFreePool` and `ExQueryPoolBlockSize` use the low-address pool below. `LowPool` keeps each block's size in a table outside its region, so there is no header in the guest's memory. A request of 0 bytes, or more than the pool holds, returns NULL.
- **Low-address pool.** Kernel data exports and kernel objects come from a host pool allocated below 2 GB (an M1 carry-over). Data exports are created and owned by the kernel, because ExEventObjectType and PsThreadObjectType must be its own type objects.

### 4.5 Object namespace and file system
- **Namespace:**
  - `\Device\CdRom0`, `\Device\Harddisk0\Partition0` (the whole disk, raw access only), `Partition1` and `Partition3`–`5` (partition 2, the Xbox system partition, is not mapped), and `\??\` symbolic links.
  - Links are created by XAPI itself (`IoCreateSymbolicLink`, called from `XapiInitProcess`) and removed with `IoDeleteSymbolicLink`. `XapiInitProcess` creates `\??\D:` -> `\Device\CdRom0` itself (0x0014AE77); the kernel creates no links.
  - `NtOpenSymbolicLinkObject` and `NtQuerySymbolicLinkObject` are supported.
  - `OBJECT_ATTRIBUTES` resolution follows `RootDirectory` plus `ObjectName` through the links to a device and a relative path. XAPI's `CreateFile`, `FindFirstFile` and `GetDiskFreeSpaceEx` (0x001455A3, 0x00145E7E, 0x0014646E) pass `RootDirectory` = `(HANDLE)-3`, the DOS devices directory (`ObDosDevicesDirectory()`), with a name like `D:\dir\file`; that resolves as `\??\D:\dir\file`. Any other `RootDirectory` must be an open directory handle.
- **Device mapping:**

  | Device | Host location | Notes |
  |---|---|---|
  | `\Device\CdRom0` | `--data` | Read-only. Writes return `STATUS_MEDIA_WRITE_PROTECTED`. |
  | `Partition0` | `<userdata>/partition0.bin` | The whole disk, 8 GB, raw only: any path below it is `STATUS_OBJECT_PATH_NOT_FOUND`. Created on first open. Reads past the end of the file return zeros, writes extend it. |
  | `Partition1` | `<userdata>/hdd/` | |
  | `Partition3`–`5` | `<userdata>/cache/<n>/` | `HalDiskCachePartitionCount` = 3. A format (below) empties the folder. |

- **Raw volumes.** A device name with nothing after it, not even a trailing `\` (`\Device\Harddisk0\Partition3`, or `\??\Z:` resolving to it), opens the device itself; with a trailing `\` it opens the root directory (as NT does). A raw volume of a partition or the disc reads zeros; the partition's discards writes (counting them), the disc's refuses them (`STATUS_MEDIA_WRITE_PROTECTED`). Reads and writes cannot pass the device's size (`STATUS_END_OF_FILE`, `STATUS_DISK_FULL`), and "write at the end of the file" is `STATUS_INVALID_PARAMETER`. A raw handle cannot be opened as a directory or deleted on close. It refuses every file information class except `FilePositionInformation` (query and set, through `NtQueryInformationFile` and `NtSetInformationFile`) with `STATUS_INVALID_DEVICE_REQUEST` (`NtQueryVolumeInformationFile` still answers the volume size classes), so it cannot be deleted, renamed, resized or time-stamped either. Only the raw volumes take the two requests below.
- **Cache-partition setup (risk M2-R5, handled).** The XBE's init flags make `XapiInitProcess` (0x0014AE08) call `XMountUtilityDrive` (0x00146766); if it fails the game quits through `XapiBootToDash` / `HalReturnToFirmware`, silently. It does this:
  1. `XapiSelectCachePartition` (0x00146562) opens `\Device\Harddisk0\partition0`, reads 0x200 bytes at offset 0x800 (the cache-partition table: magic 0x97315286, version 2, 12-byte entries of title id, partition index and valid flag), picks a partition in 3..2+`HalDiskCachePartitionCount`, flags whether the title is new, writes the table back and closes. `partition0.bin` keeps the table between runs, so the first run of a fresh `--userdata` formats and later runs do not.
  2. If a format is needed, `xapi__FUN_0014AF17` (0x0014AF17) opens the raw volume `\Device\Harddisk0\Partition<n>` (access 0x100003, share 0, options 0x18), sends `IOCTL_DISK_GET_DRIVE_GEOMETRY` (0x70000, 0x18-byte `DISK_GEOMETRY`, `BytesPerSector` at +0x14) and `IOCTL_DISK_GET_PARTITION_INFO` (0x74004, 0x20-byte `PARTITION_INFORMATION`, `PartitionLength` at +8), writes a FATX superblock, FAT and root directory from offset 0, and sends `FSCTL_DISMOUNT_VOLUME` (0x90020).
  3. Then `xapi__FUN_0014A8D0` (0x0014A8D0) queries the volume through `...\Partition<n>\` (the root directory) and `IoCreateSymbolicLink` links `\??\Z:` to `\Device\Harddisk0\Partition<n>`.
  "Format" here: the raw writes are discarded, and the dismount of a raw volume that was written to empties the partition's host folder (keeping the folder) and logs `format <device>: emptied <host folder>` once. A dismount without writes, and the disc or the whole disk, do nothing.
- **Case-insensitive** like FATX. `xplat` resolves the real case on case-sensitive host file systems.
- **File calls:**
  - `NtCreateFile` and `NtOpenFile`: all dispositions, plus `FILE_DIRECTORY_FILE`, `FILE_NON_DIRECTORY_FILE` and `FILE_SYNCHRONOUS_IO_*`.
  - `NtReadFile` and `NtWriteFile`: explicit offset or current position, completing synchronously (M2-D4).
  - `NtQueryInformationFile` and `NtSetInformationFile`: position, standard, basic, network-open, end-of-file, disposition, rename.
  - `NtQueryVolumeInformationFile`: size and free space.
  - `NtQueryDirectoryFile`: `*` and `?` wildcards, restart scan.
  - `NtFlushBuffersFile`, and `NtClose` on files.
  - `NtDeviceIoControlFile` (raw handles only): `IOCTL_DISK_GET_DRIVE_GEOMETRY` (fixed media, 512-byte sectors, 63 sectors per track, 255 heads, cylinders covering the device) and `IOCTL_DISK_GET_PARTITION_INFO` (the device's size as `PartitionLength`, starting offset 0, which nothing reads). A buffer that is too small is `STATUS_BUFFER_TOO_SMALL`; any other code is `STATUS_NOT_IMPLEMENTED` with a warning; a file or directory handle is `STATUS_INVALID_DEVICE_REQUEST`.
  - `NtFsControlFile`: `FSCTL_DISMOUNT_VOLUME` on a raw volume (see the cache-partition setup). Other codes are `STATUS_NOT_IMPLEMENTED` with a warning.
- **Logging.** Every `NtCreateFile` / `NtOpenFile` logs one INFO line (Xbox path → host path, status). The first successful `NtReadFile` of each file object is logged too (`NtReadFile "<device path>": first read of N bytes at offset X`), which shows that a file was really read without logging every read. The open and first-read lines are checked by the unit tests (`tests/xkrnl/test_files.cpp`); the boot reads no disc file before the frontier (criterion 2), so the integration test does not look for them.
- **Not supported in M2:** named objects (an `ObjectName` passed to `NtCreateEvent`) and `OBJECT_ATTRIBUTES.RootDirectory` values that are neither the DOS devices directory nor an open directory. A named object returns `STATUS_NOT_IMPLEMENTED` with a one-time warning (M2-D7). A bad `RootDirectory` fails the call: `STATUS_INVALID_HANDLE` for a handle that is not open (with a one-time warning), `STATUS_NOT_A_DIRECTORY` for an open file, `STATUS_OBJECT_TYPE_MISMATCH` for a handle of another kind (an event, say). Unknown `CreateOptions` bits and unsupported `ByteOffset` values also return `STATUS_NOT_IMPLEMENTED` / `STATUS_INVALID_PARAMETER`. The trap loop adds support if the boot path needs it.
- **Path rules.** A name component containing `/`, `:`, `*`, `?`, `"`, `<`, `>`, `|` or a control character, made only of dots and spaces (so `..`), or equal to a Windows reserved device name (`NUL`, `CON`, `PRN`, `AUX`, `COM1`–`9`, `LPT1`–`9`, with or without an extension) returns `STATUS_OBJECT_NAME_INVALID`. FATX forbids those characters, and without this check a guest path could leave the device's host folder, or reach an NTFS alternate data stream or a host device. A device whose host folder is not configured is not mapped. `FILE_DELETE_ON_CLOSE` takes effect only once the open succeeded, and is refused on the read-only disc (`STATUS_MEDIA_WRITE_PROTECTED`). Directory entries with names over 42 characters (the FATX limit) are not listed.

### 4.6 Time, settings, firmware and Rtl
- **Time:**
  - `KeQuerySystemTime` is host UTC in 100 ns units since 1601.
  - `KeQueryInterruptTime` is monotonic.
  - `KeTickCount` (a data export read directly by guest code) is updated every 1 ms by a host tick thread.
  - `KeDelayExecutionThread` sleeps, alertable if requested.
  - `KeStallExecutionProcessor` busy-waits.
- **Settings.** `ExQueryNonVolatileSetting` answers from a fixed table of defaults (the values of a retail NTSC-U console set up in English): English, NTSC-M, 480p-capable, widescreen off, no parental control. Reading them from a host config file is later work; M2 has no override. Unknown setting IDs return `STATUS_OBJECT_NAME_NOT_FOUND` plus a one-time warning.
- **TV encoder.** `AvSendTVEncoderOption` answers only `AV_QUERY_AV_CAPABILITIES` (option 6): the AV pack from `HalBootSMCVideoMode` (SMC code mapped to the `AV_PACK_*` value, so HDTV is 4), plus `XC_FACTORY_AV_REGION` (NTSC-M, 60 Hz) and the user's `XC_VIDEO_FLAGS` (480p). For this console the result is `0x00480104`, the first word of the 640x480 480p HDTV row of D3D's display-mode table, which is what `D3D_GetAdapterModeCount` and `D3D_EnumAdapterModes` scan before `Direct3D_CreateDevice`. Every other option follows M2-D7: a one-time warning, `*Result` set to 0 when given, and `STATUS_NOT_IMPLEMENTED`.
- **Hardware data exports.** `XboxHardwareInfo` gets plausible retail values. `XboxHDKey`, `XboxSignatureKey` and `XboxAlternateSignatureKeys` are zero, so saves won't be valid on a real Xbox. `LaunchDataPage` is null.
- **Firmware and shutdown:**
  - `HalReturnToFirmware` and `HalInitiateShutdown` raise the process-exit signal.
  - `HalIsResetOrShutdownPending` returns false.
  - `HalRegisterShutdownNotification` stores the callback.
  - `HalBootSMCVideoMode` is set to a retail value.
- **Rtl:**
  - `RtlInitAnsiString`, `RtlEqualString`, `RtlCompareMemoryUlong`;
  - `RtlTimeToTimeFields` and `RtlTimeFieldsToTime`;
  - `RtlNtStatusToDosError`, from a table limited to the statuses `xkrnl` returns;
  - `Rtl{Initialize,Enter,Leave}CriticalSection`, using the Xbox `RTL_CRITICAL_SECTION` layout on top of the dispatcher.
- **SEH forwards (x86-only).** `RtlUnwind` and `RtlRaiseException` forward to ntdll. Guest SEH frames are real Windows frames, and `EXCEPTION_RECORD` has the same layout.
- **SHA-1.** `XcSHAInit`, `XcSHAUpdate` and `XcSHAFinal` (save signatures) use a small SHA-1, unit-tested against FIPS 180 vectors.

## 5. XPP stubs (`libs/xapi/src/xpp.cpp`)

These are hardware-facing XAPI entry points that report "nothing attached". The six below are added up front, before any trap hits them: the plan registers the known XPP set ahead of the trap loop, so the boot does not stop on each one in turn. Any other XPP entry point is added only when a trap hits it. Each stub gets a Ghidra calling-convention check and a registry entry.

| Function | Stub behavior |
|---|---|
| `XInitDevices` | no-op |
| `XGetDevices` | returns 0 |
| `XGetDeviceChanges` | returns FALSE |
| `XInputOpen` | returns NULL, last error `ERROR_DEVICE_NOT_CONNECTED` |
| `XInputGetState` | returns `ERROR_DEVICE_NOT_CONNECTED` |
| `XMountMUA` | returns `ERROR_DEVICE_NOT_CONNECTED` |

Real input and memory units come in M4. Most of XPP's ~185 unnamed functions are USB internals that become unreachable once the entry points are replaced.

## 6. `libs/xplat` API

A C API, so the same header works for any backend. The SDL3 backend is written in C++. SDL3 is a pinned git submodule (`external/SDL`) at the newest `release-3.*` tag when the work starts; the tag is recorded in the plan. It builds static, with tests, examples and the shared library disabled.

| Area | Functions | Backend |
|---|---|---|
| Threads | `xplat_thread_create(fn, arg, stack_size, name)`, `_join`, `_detach`, `_current_id`, `_set_priority`, `_exit`, `xplat_sleep_ns`, `xplat_yield` | SDL3; `_exit` per-OS |
| Sync | `xplat_mutex_*` (create, lock, try_lock, unlock, destroy), `xplat_cond_*` (create, wait, wait_timeout_ns, signal, broadcast, destroy) | SDL3 |
| Time | `xplat_monotonic_ns`, `xplat_utc_ns` | SDL3 |
| Files | `xplat_file_open(path, mode)`, `_read_at`, `_write_at`, `_size`, `_set_size`, `_flush`, `_close`; `xplat_stat`, `xplat_is_link`, `xplat_list_dir`, `xplat_mkdir`, `xplat_remove`, `xplat_rename`, `xplat_resolve_case` | SDL3, with per-OS backends for `set_size`, `resolve_case` and `is_link` (SDL3 cannot tell a link from what it points to: `xplat_stat` follows links on POSIX and, on Windows, reads the link's own attributes while ignoring the reparse-point bit, so a directory link looks like a directory either way; `xplat_is_link` looks at the path itself) |
| Virtual memory | `xplat_vm_reserve(address, size, below_2gb)`, `_commit`, `_decommit`, `_release`, `_protect`, `_query`, `_page_size`, `_granularity` | per-OS backend (Win32) |

Each per-OS backend file starts with a comment explaining why SDL3 isn't enough there.

## 7. Verification

- **Unit tests** (doctest, run on the x86 preset; the portable ones also run on x64):
  - **xkrnl:** every implemented function, called directly with Xbox-layout structures. Required cases:
    - wait and signal semantics for every object type, including WaitAll, timeouts and alertable APC delivery;
    - critical-section contention across two threads;
    - path resolution through symbolic links;
    - create, read, write and query on a temp `userdata`;
    - a write to `D:` refused;
    - a wildcard directory listing;
    - virtual memory staying below 2 GB;
    - SHA-1 test vectors.
  - **xplat:** the full API against temp folders and real threads.
  - **Registry and policy:** for a synthetic `xdk.csv`, each outcome (registered, native, trapped) is applied, and `fs:` skipping follows the actual patch set.
- **Header-overwrite spike:** the §3.2 checks, kept as permanent tests.
- **Crash filter on a guest thread:** a test thread created through `PsCreateSystemThreadEx` takes a deliberate access violation. The test asserts the `CRASH` block appears (an M1 carry-over).
- **Integration test (gated on `JSRF_XBE`):**
  - The golden file tracks the frontier. The trap loop updates it each time a trap is resolved, and the final golden is the `Direct3D_CreateDevice` line.
  - The test asserts no `CRASH`, exit code `0x7A`, and exactly one `TRAP` line (the frontier).
  - It also asserts the four `IoCreateSymbolicLink` lines for `D:`, `T:`, `U:` and `Z:` (criterion 2). It does not look for a `D:\Media` read, because none happens before the frontier.
  - A second test starts the host with a `--data` folder that does not exist and expects exit code 1 and a message naming the folder (it needs no game files).
  - The refusal test from M1 stays.

## 8. Execution order (for the plan)

Fixed foundation tasks, in order:
1. SDL3 submodule and the `xplat` API with tests.
2. Lifetime: `HostRuntime` owns threads and kernel state, and `boot()` waits for the process-exit signal. The low-address pool (§4.4) arrives here, because thread contexts need it; task 7 adds the memory functions.
3. **Spike:** put the XBE header on the PE header page, and run the §3.2 checks. Stop and rule on failure. A plain overwrite failed (the first exception crashed), and the ruling was the hybrid page of §3.2, which passes.
4. Replacement registry, patch policy, the `fs:` skip fix, and the new startup counts line.
5. Kernel core: NTSTATUS codes, Xbox structures with `static_assert`s, objects and handles, the dispatcher, IRQL.
6. Threads, including the guest-thread crash test and the `0x00147EBB` Ghidra cleanup with re-export.
7. Memory and the low-address pool.
8. Object namespace and file I/O.
9. Time and the tick thread; DPCs and timers.
10. Settings, `Hal*`, `Rtl*`, `Xc*`.
11. XPP stubs.
12. **Trap loop.** Repeat until the frontier is `Direct3D_CreateDevice`:
    1. Run boot and read the trap.
    2. Check the function's usage and calling convention in Ghidra.
    3. Write a failing unit test.
    4. Implement it and register it.
    5. Update the golden file.
    6. Commit.

    Limits:
    - **Iteration cap.** Stop after 25 iterations without reaching the frontier and report.
    - **Out of scope.** Stop and report immediately if a trap names a DSOUND or XGRAPHC function before `Direct3D_CreateDevice`, or needs a subsystem this spec doesn't cover.
    - **D3D8 before `Direct3D_CreateDevice`** (amended). A D3D8 trap before the frontier is not an automatic stop. If Ghidra shows the function and every callee are hardware-free (§1 criterion 1 lists the tests), add a `redirect=no` override row justified in Ghidra, so the function runs natively, and carry on. Stop and report, with no override, if the function is not hardware-free or if more than 8 overrides would be needed; that function's trap then becomes the M2 frontier.
13. Docs: README (the new frontier behavior and the startup counts line), AGENTS.md (the registry and policy workflow), and the umbrella-spec amendments (D4, §7.3).

## 9. Risks

| # | Risk | Mitigation |
|---|---|---|
| M2-R1 | Overwriting our own PE header breaks something Windows reads later | Task 3 spike with permanent tests. **Materialized:** a plain overwrite crashed the first exception. Resolved with the hybrid page of §3.2 (XBE header plus `"MZ"`, `e_lfanew` and a copy of the NT headers); the spike and its permanent test pass. The old fallback (patch absolute header reads plus a relocated copy with rebased pointers) was not needed. |
| M2-R2 | Native XAPI touches kernel layouts we don't model (`OBJECT_HEADER`, KTHREAD fields such as LastError, KPRCB) | Xbox-exact layouts with `static_assert`s. Every trap-loop Ghidra check records the fields touched. Untouched fields stay zero, as on a fresh Xbox. |
| M2-R3 | Code depends on asynchronous I/O returning `STATUS_PENDING` | M2-D4 is documented. Revisit if a trap or hang shows it. |
| M2-R4 | Several game threads make the frontier trap nondeterministic | The integration test requires the same frontier line on 5 runs. Investigate races if it flakes; don't paper over them. |
| M2-R5 | Cache-partition setup issues disk IOCTLs and expects FATX metadata | Handled (§4.5): raw volumes, `Partition0`, the two IOCTLs and `FSCTL_DISMOUNT_VOLUME`. A "formatted" cache is an empty folder. |
| M2-R6 | The global dispatch lock deadlocks against the dispatcher lock | Lock order is always dispatch lock first, then the timer-queue lock, then the dispatcher lock, documented in code, plus a check that aborts in every build (not only debug builds) on a recursive dispatcher lock or a raise to DISPATCH_LEVEL while holding it. |
