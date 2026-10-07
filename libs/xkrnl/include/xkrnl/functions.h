#pragma once
// The guest-callable xboxkrnl.exe functions xkrnl implements (spec M2 §4), grouped by family. Every declaration was
// checked in Ghidra against a call site in default.xbe (arguments pushed, callee convention); the comment above
// each group says where. Ordinals are in libs/xkrnl/src/implementations.cpp.
#include "xkrnl/xbox_types.h"

namespace xkrnl {

// ---- Objects and handles (src/ob.cpp) ----
// Checked in Ghidra (default.xbe):
//   NtClose: XAPI's CloseHandle (0x00145585): push handle; call [0x001C3F60].
//   ObReferenceObjectByHandle: XAPI's SetThreadPriority (0x00147CC0; it maps 15 to 16 and -15 to -16, then calls
//     KeSetBasePriorityThread through [0x001C4068] at 0x00147CF2): push &object; push [PsThreadObjectType
//     slot 0x001C406C]; push handle; call [0x001C4034]. The type is the value held in the data thunk, so
//     ExEventObjectType and PsThreadObjectType must be the kernel's own OBJECT_TYPE addresses (spec M2 §4.1, §4.4).
//   ObfDereferenceObject: same function, 0x00147CF8: mov ecx, <the object pointer>;
//     call [0x001C4030] (fastcall, object in ECX).
NTSTATUS XBOXAPI NtClose(HANDLE Handle);
NTSTATUS XBOXAPI ObReferenceObjectByHandle(HANDLE Handle, xmem::GuestPtr<OBJECT_TYPE> ObjectType,
                                           xmem::GuestPtr<PVOID> ReturnedObject);
void XFASTCALL ObfDereferenceObject(PVOID Object);   // Object in ECX

// ---- Events and waits (src/ke_dispatcher.cpp) ----
// Checked in Ghidra (default.xbe):
//   NtCreateEvent: XAPI's CreateEventA (0x00145AC5): pushes InitialState, EventType (1 = synchronization when the
//     caller's bManualReset is 0), ObjectAttributes, &EventHandle; call [0x001C3F98]. It tests the result against
//     0x40000000 (STATUS_OBJECT_NAME_EXISTS).
//   NtSetEvent: XAPI's SetEvent (0x00145B26): push 0 (PreviousState); push handle; call [0x001C3FA0].
//   NtClearEvent: XAPI's ResetEvent (0x00145B46): push handle; call [0x001C3FA4].
//   KeSetEvent: FUN_001BD767 at 0x001BD80E: push 0 (Wait); push 0 (Increment); push &event; call [0x001C4014].
//   KeWaitForSingleObject: FUN_001BD888 at 0x001BD8D7: push 0 (Timeout), 0 (Alertable), 0 (WaitMode), 0 (WaitReason);
//     push &event; call [0x001C4018].
//   NtWaitForSingleObject: XAPI's FUN_00145F8B at 0x00146031: push 0 (Timeout); push 0 (Alertable); push handle;
//     call [0x001C3FBC].
//   NtWaitForSingleObjectEx: XAPI's FUN_00145B64 (WaitForSingleObjectEx) at 0x00145B81: push Timeout; push Alertable;
//     push 1 (WaitMode = UserMode); push handle; call [0x001C3FA8]. It loops while the result is 0x101
//     (STATUS_ALERTED) and Alertable is set; STATUS_USER_APC (0xC0, which is also WAIT_IO_COMPLETION) is returned
//     to the game as is.
//   NtWaitForMultipleObjectsEx: XAPI's FUN_00145BA8 (WaitForMultipleObjectsEx) at 0x00145BFF: pushes Timeout,
//     Alertable, 1 (WaitMode), WaitType (1 = WaitAny when bWaitAll is 0), &handles, Count (sign-extended byte);
//     call [0x001C3FAC]. The same function rejects Count > 0x40 itself with STATUS_INVALID_PARAMETER.
NTSTATUS XBOXAPI NtCreateEvent(xmem::GuestPtr<HANDLE> EventHandle, xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                               ULONG EventType, BOOLEAN InitialState);
NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, xmem::GuestPtr<LONG> PreviousState);
NTSTATUS XBOXAPI NtClearEvent(HANDLE EventHandle);
LONG XBOXAPI KeSetEvent(xmem::GuestPtr<KEVENT> Event, LONG Increment, BOOLEAN Wait);
NTSTATUS XBOXAPI KeWaitForSingleObject(PVOID Object, ULONG WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                       xmem::GuestPtr<LARGE_INTEGER> Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, xmem::GuestPtr<LARGE_INTEGER> Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         xmem::GuestPtr<LARGE_INTEGER> Timeout);
NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, xmem::GuestPtr<HANDLE> Handles, ULONG WaitType,
                                            KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                            xmem::GuestPtr<LARGE_INTEGER> Timeout);

// ---- IRQL (src/ke_irql.cpp) ----
// Checked in Ghidra (default.xbe):
//   KfRaiseIrql: FUN_001A1B7C at 0x001A1BA2: mov cl, 2 (DISPATCH_LEVEL) before the call to [0x001C40D4]; no pushes;
//     the old IRQL is stored from AL right after.
//   KfLowerIrql: FUN_001BD888 at 0x001BD8C6: mov cl, [saved old IRQL]; call [0x001C4004]; no pushes.
//   KeRaiseIrqlToDpcLevel: same function at 0x001BD8A3: call [0x001C4008] with nothing pushed; the old IRQL comes
//     back in AL (stored through CL at 0x001BD8B1).
KIRQL XFASTCALL KfRaiseIrql(KIRQL NewIrql);   // NewIrql in CL, the old IRQL returned in AL
void XFASTCALL KfLowerIrql(KIRQL NewIrql);    // NewIrql in CL
KIRQL XBOXAPI KeRaiseIrqlToDpcLevel();

// ---- Threads (src/ps_thread.cpp) ----
// Checked in Ghidra (default.xbe):
//   PsCreateSystemThreadEx: XAPI's CreateThread (0x00147F53): 10 arguments pushed before call [0x001C4088] at
//     0x00147F8C: &ThreadHandle, 0 (extension size), stack size, TlsDataSize ([0x0027DCE0]), lpThreadId,
//     StartRoutine, StartContext, CreateSuspended (dwCreationFlags >> 2 & 1), 0 (DebuggerThread), 0x147EBB
//     (SystemRoutine). RET 0x18 is XAPI's own; the kernel function is stdcall.
//   PsTerminateSystemThread: the end of XAPI's thread startup (0x00147EBB..0x00147F52): push exit code;
//     call [0x001C4084]; int3.
//   NtSuspendThread / NtResumeThread: XAPI's SuspendThread (0x00147DAC) and ResumeThread (0x00147DD2): push
//     &count (the argument slot, which receives the previous count); push handle; call [0x001C4078] / [0x001C407C].
//   KeSetBasePriorityThread: XAPI's SetThreadPriority (0x00147CC0) at 0x00147CF2: push increment; push thread
//     (the object ObReferenceObjectByHandle returned); call [0x001C4068]. The result is unused there.
//   KeQueryBasePriorityThread: XAPI's GetThreadPriority (0x00147D12) at 0x00147D30: push thread; call [0x001C4070];
//     the result is the increment.
//   KeSetDisableBoostThread: XAPI's SetThreadPriorityBoost (0x00147D66) at 0x00147D8C: push (disable != 0);
//     push thread; call [0x001C4074].
NTSTATUS XBOXAPI PsCreateSystemThreadEx(xmem::GuestPtr<HANDLE> ThreadHandle, ULONG ThreadExtensionSize,
                                        ULONG KernelStackSize, ULONG TlsDataSize, xmem::GuestPtr<HANDLE> ThreadId,
                                        PKSTART_ROUTINE StartRoutine, PVOID StartContext, BOOLEAN CreateSuspended,
                                        BOOLEAN DebuggerThread, PKSYSTEM_ROUTINE SystemRoutine);
void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus);   // never returns
NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, xmem::GuestPtr<ULONG> PreviousSuspendCount);
NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, xmem::GuestPtr<ULONG> PreviousSuspendCount);
LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment);   // returns the old increment
LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread);
ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable);   // returns the old value

// ---- Virtual memory (src/mm.cpp) ----
// Checked in Ghidra (default.xbe); all stdcall:
//   NtAllocateVirtualMemory: XAPI's VirtualAlloc (0x00145A2F) at 0x00145A42: push Protect; push AllocationType;
//     push &RegionSize; push 0 (ZeroBits); push &BaseAddress. It returns the updated *BaseAddress on success. The
//     heap code (0x001493B8) reserves with (MEM_RESERVE, PAGE_READWRITE) at 0x001495F3, then commits inside the
//     reservation with (MEM_COMMIT, PAGE_READWRITE) at 0x0014962C. Its large-block allocator
//     (xapi__FUN_001497DC) calls at 0x00149E4A with BaseAddress NULL, AllocationType MEM_COMMIT | (zero ? 0 :
//     MEM_NOZERO), PAGE_READWRITE and no MEM_RESERVE: NT treats that as reserve and commit in one go.
//   NtFreeVirtualMemory: XAPI's VirtualFree (0x00145A5D) at 0x00145A7E: push FreeType; push &RegionSize;
//     push &BaseAddress. XAPI itself returns STATUS_INVALID_PARAMETER (0xC000000D) when MEM_RELEASE (0x8000) comes
//     with a non-zero size. The heap code releases with MEM_RELEASE (0x8000) at 0x0014964D. Its realloc
//     (xapi__FUN_0014A12E) at 0x0014A2D6 trims a large block with MEM_RELEASE on &(block + new size), a non-zero tail
//     size and no reservation base: a partial release inside one allocation.
//   NtProtectVirtualMemory: XAPI's VirtualProtect (0x00145A99) at 0x00145AAB: push OldProtect; push NewProtect;
//     push &RegionSize; push &BaseAddress.
//   NtQueryVirtualMemory: the heap code at 0x00149557: push &mbi; push BaseAddress (two arguments only: the Xbox
//     has no class or length). It reads BaseAddress at +0, RegionSize at +0x0C and State at +0x10 (0x10000 = MEM_FREE,
//     0x1000 = MEM_COMMIT, 0x2000 = MEM_RESERVE), which fixes the layout of MEMORY_BASIC_INFORMATION.
NTSTATUS XBOXAPI NtAllocateVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, ULONG_PTR ZeroBits,
                                         xmem::GuestPtr<SIZE_T> RegionSize, ULONG AllocationType, ULONG Protect);
NTSTATUS XBOXAPI NtFreeVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, xmem::GuestPtr<SIZE_T> RegionSize,
                                     ULONG FreeType);
NTSTATUS XBOXAPI NtProtectVirtualMemory(xmem::GuestPtr<PVOID> BaseAddress, xmem::GuestPtr<SIZE_T> RegionSize,
                                        ULONG NewProtect, xmem::GuestPtr<ULONG> OldProtect);
NTSTATUS XBOXAPI NtQueryVirtualMemory(PVOID BaseAddress, xmem::GuestPtr<MEMORY_BASIC_INFORMATION> MemoryInformation);

// ---- Contiguous and system memory (src/mm.cpp) ----
// Checked in Ghidra (default.xbe); all stdcall:
//   MmAllocateContiguousMemory: 0x00147427 (a XAPI startup function): push 0x1000 (NumberOfBytes); result is NULL on
//     failure (STATUS_NO_MEMORY, 0xC0000017, is returned by the caller).
//   MmAllocateContiguousMemoryEx: D3D_AllocContiguousMemory (0x00199B40) at 0x00199B56: push 0x404
//     (PAGE_READWRITE | PAGE_WRITECOMBINE); push Alignment; push 0x7FFFFFF (HighestAcceptableAddress); push 0
//     (LowestAcceptableAddress); push NumberOfBytes.
//   MmFreeContiguousMemory: 0x00199B60, a one-instruction thunk jumping to [0x001C404C]; called with one argument.
//   MmGetPhysicalAddress: DSOUND at 0x001A54AD: push BaseAddress (one argument).
//   MmQueryAllocationSize: D3D/DSOUND at 0x00198744 and 0x001A0E5C: push BaseAddress (one argument).
//   MmLockUnlockBufferPages: DSOUND at 0x001A548D: push 0 (UnlockPages); push NumberOfBytes; push BaseAddress.
//   MmLockUnlockPhysicalPage: D3D/DSOUND at 0x001C319D: push 1 (UnlockPage); push PhysicalAddress.
//   MmPersistContiguousMemory: 0x0014744E: push 1 (Persist); push 0x1000 (NumberOfBytes); push BaseAddress.
//   MmAllocateSystemMemory: XAPI at 0x00145757: push 4 (PAGE_READWRITE); push 0x10000 (NumberOfBytes); NULL means
//     failure.
//   MmFreeSystemMemory: XAPI at 0x001457AA: push 0x10000 (NumberOfBytes); push BaseAddress; the result is unused.
//   MmSetAddressProtect: 0x001BEF26: push NewProtect; push 0x20 (NumberOfBytes); push BaseAddress.
//   MmQueryAddressProtect: 0x001BEEF9 (a loop over the XBE's section pages at 0x001BEEA9): push VirtualAddress (one
//     argument); the result's 0x6 bits (READONLY, READWRITE) are tested.
//   MmLockUnlockPhysicalPage, MmQueryAllocationSize and MmGetPhysicalAddress have callers only in D3D and DSOUND
//     code (addresses 0x0018xxxx..0x001Cxxxx); those callers are trapped or replaced later, and the signatures
//     follow the XDK prototypes.
PVOID XBOXAPI MmAllocateContiguousMemory(ULONG NumberOfBytes);
PVOID XBOXAPI MmAllocateContiguousMemoryEx(ULONG NumberOfBytes, ULONG_PTR LowestAcceptableAddress,
                                           ULONG_PTR HighestAcceptableAddress, ULONG Alignment, ULONG ProtectionType);
void XBOXAPI MmFreeContiguousMemory(PVOID BaseAddress);
ULONG_PTR XBOXAPI MmGetPhysicalAddress(PVOID BaseAddress);
ULONG XBOXAPI MmQueryAllocationSize(PVOID BaseAddress);
void XBOXAPI MmLockUnlockBufferPages(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN UnlockPages);
void XBOXAPI MmLockUnlockPhysicalPage(ULONG_PTR PhysicalAddress, BOOLEAN UnlockPage);
void XBOXAPI MmPersistContiguousMemory(PVOID BaseAddress, ULONG NumberOfBytes, BOOLEAN Persist);
PVOID XBOXAPI MmAllocateSystemMemory(ULONG NumberOfBytes, ULONG Protect);
ULONG XBOXAPI MmFreeSystemMemory(PVOID BaseAddress, ULONG NumberOfBytes);
void XBOXAPI MmSetAddressProtect(PVOID BaseAddress, ULONG NumberOfBytes, ULONG NewProtect);
ULONG XBOXAPI MmQueryAddressProtect(PVOID VirtualAddress);

// ---- Pool (src/ex_pool.cpp) ----
// Checked in Ghidra (default.xbe); all stdcall:
//   ExAllocatePool: 0x001BCBD4: push 0xB4 (NumberOfBytes); NULL is tested.
//   ExAllocatePoolWithTag: the DSOUND allocator at 0x001A0DE3, call at 0x001A0DEC: push Tag; push NumberOfBytes (its
//     callers pass the tag 0x61645344, 'DSda').
//   ExFreePool: 0x001BCC42: push the block (one argument).
//   ExQueryPoolBlockSize: the same DSOUND allocator at 0x001A0DF9: push the block; the result (the block's size in
//     bytes) is used to zero it.
PVOID XBOXAPI ExAllocatePool(ULONG NumberOfBytes);
PVOID XBOXAPI ExAllocatePoolWithTag(ULONG NumberOfBytes, ULONG Tag);
void XBOXAPI ExFreePool(PVOID P);
ULONG XBOXAPI ExQueryPoolBlockSize(PVOID PoolBlock);

// ---- Object namespace (src/io_namespace.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall:
//   IoCreateSymbolicLink: XapiInitProcess (0x0014AE08) at 0x0014AE77: push &"\Device\CdRom0" (OBJECT_STRING at
//     0x0022DFEC); push &"\??\D:" (0x0022DFE4); call. It accepts STATUS_OBJECT_NAME_COLLISION as success.
//   IoDeleteSymbolicLink: XUnmountAlternateTitleA (0x00146851): builds "\??\%c:" in an OBJECT_STRING, calls it with
//     that one argument.
//   NtOpenSymbolicLinkObject / NtQuerySymbolicLinkObject: XLaunchNewImageA (0x00147532): NtOpenSymbolicLinkObject(
//     &handle, &ObjectAttributes) with RootDirectory 0 and the name "\??\D:"; then NtQuerySymbolicLinkObject(handle,
//     &{Length 0, MaximumLength 0x208, Buffer}, NULL), so ReturnedLength may be NULL; then NtClose.
NTSTATUS XBOXAPI IoCreateSymbolicLink(xmem::GuestPtr<OBJECT_STRING> SymbolicLinkName,
                                      xmem::GuestPtr<OBJECT_STRING> DeviceName);
NTSTATUS XBOXAPI IoDeleteSymbolicLink(xmem::GuestPtr<OBJECT_STRING> SymbolicLinkName);
NTSTATUS XBOXAPI NtOpenSymbolicLinkObject(xmem::GuestPtr<HANDLE> LinkHandle,
                                          xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes);
NTSTATUS XBOXAPI NtQuerySymbolicLinkObject(HANDLE LinkHandle, xmem::GuestPtr<OBJECT_STRING> LinkTarget,
                                           xmem::GuestPtr<ULONG> ReturnedLength);

// ---- Files (src/io_file.cpp, src/io_info.cpp, src/io_directory.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall, from XAPI's wrappers:
//   NtCreateFile: CreateFile (xapi__FUN_001455A3, 0x001455A3): pushes CreateOptions, CreateDisposition, ShareAccess,
//     FileAttributes (& 0x7FA7), AllocationSize (0), &IoStatusBlock, &ObjectAttributes, DesiredAccess (| 0x100080),
//     &FileHandle. Its OBJECT_ATTRIBUTES has RootDirectory (HANDLE)-3, the DOS devices directory, and ObjectName
//     "D:\dir\file" with no "\??\" prefix. The Win32 dispositions map to 1 OPEN, 2 CREATE, 3 OPEN_IF, 4 OVERWRITE,
//     5 OVERWRITE_IF; the result's Information 3 (OVERWRITTEN) and 1 (OPENED) become ERROR_ALREADY_EXISTS.
//   NtOpenFile: FindFirstFile (xapi__FUN_00145E7E, 0x00145E7E): access 0x100001, share 3, options 0x4021
//     (DIRECTORY_FILE | SYNCHRONOUS_IO_NONALERT | 0x4000); the directory name keeps its trailing backslash.
//     GetDiskFreeSpaceEx (xapi__FUN_0014646E, 0x0014646E): options 0x800021.
//   NtReadFile / NtWriteFile: ReadFile / WriteFile (xapi__FUN_00145F8B / xapi__FUN_00146078): push ByteOffset,
//     Length, Buffer, IoStatusBlock, ApcContext, ApcRoutine, Event, FileHandle. A PENDING result would make XAPI wait
//     on the handle, but M2-D4 never returns it.
//   NtQueryInformationFile / NtSetInformationFile: SetFilePointer (xapi__FUN_0014614E, 0x0014614E): class 14
//     (FilePositionInformation, 8 bytes) and class 0x22 (FileNetworkOpenInformation, 0x38 bytes).
//   NtQueryVolumeInformationFile: GetDiskFreeSpaceEx: class 3 (FileFsSizeInformation, 0x18 bytes).
//   NtQueryDirectoryFile: FindFirstFile: Length 0x148, class 1 (FileDirectoryInformation), FileMask an
//     OBJECT_STRING (a "*.*" mask is passed as an empty string), RestartScan 0.
//   NtFlushBuffersFile: FlushFileBuffers (xapi__FUN_00146310, 0x00146310): NtFlushBuffersFile(handle, &IoStatusBlock).
NTSTATUS XBOXAPI NtCreateFile(xmem::GuestPtr<HANDLE> FileHandle, ACCESS_MASK DesiredAccess,
                              xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                              xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                              xmem::GuestPtr<LARGE_INTEGER> AllocationSize, ULONG FileAttributes, ULONG ShareAccess,
                              ULONG CreateDisposition, ULONG CreateOptions);
NTSTATUS XBOXAPI NtOpenFile(xmem::GuestPtr<HANDLE> FileHandle, ACCESS_MASK DesiredAccess,
                            xmem::GuestPtr<OBJECT_ATTRIBUTES> ObjectAttributes,
                            xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG ShareAccess, ULONG OpenOptions);
NTSTATUS XBOXAPI NtReadFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                            xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, PVOID Buffer, ULONG Length,
                            xmem::GuestPtr<LARGE_INTEGER> ByteOffset);
NTSTATUS XBOXAPI NtWriteFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                             xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, PVOID Buffer, ULONG Length,
                             xmem::GuestPtr<LARGE_INTEGER> ByteOffset);
NTSTATUS XBOXAPI NtFlushBuffersFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock);
NTSTATUS XBOXAPI NtQueryInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                        PVOID FileInformation, ULONG Length, ULONG FileInformationClass);
NTSTATUS XBOXAPI NtSetInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                      PVOID FileInformation, ULONG Length, ULONG FileInformationClass);
NTSTATUS XBOXAPI NtQueryVolumeInformationFile(HANDLE FileHandle, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock,
                                              PVOID FsInformation, ULONG Length, ULONG FsInformationClass);
NTSTATUS XBOXAPI NtQueryDirectoryFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                      xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, PVOID FileInformation,
                                      ULONG Length, ULONG FileInformationClass, xmem::GuestPtr<OBJECT_STRING> FileMask,
                                      BOOLEAN RestartScan);

// ---- Raw disk access (src/io_raw.cpp) ----
// Checked in Ghidra (default.xbe), both stdcall with ten arguments, from the cache-partition format
// xapi__FUN_0014AF17 (0x0014AF17), called by XMountUtilityDrive (0x00146766):
//   NtDeviceIoControlFile: the call through ESI at 0x0014AF7A pushes OutputBufferLength 0x18, OutputBuffer
//     (&geometry), InputBufferLength 0, InputBuffer 0, IoControlCode 0x70000, &IoStatusBlock, ApcContext 0,
//     ApcRoutine 0, Event 0, FileHandle. At 0x0014AFB6 the same call has code 0x74004 and a 0x20-byte
//     output. DISK_GEOMETRY.BytesPerSector is read at +0x14 (0x0014AF91) and PARTITION_INFORMATION.PartitionLength at
//     +8 (0x0014AFFA).
//   NtFsControlFile: 0x0014B20A pushes four zeros (OutputBuffer, OutputBufferLength, InputBuffer,
//     InputBufferLength), code 0x90020 (FSCTL_DISMOUNT_VOLUME), &IoStatusBlock, three zeros and the handle.
NTSTATUS XBOXAPI NtDeviceIoControlFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                       xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG IoControlCode,
                                       PVOID InputBuffer, ULONG InputBufferLength, PVOID OutputBuffer,
                                       ULONG OutputBufferLength);
NTSTATUS XBOXAPI NtFsControlFile(HANDLE FileHandle, HANDLE Event, PIO_APC_ROUTINE ApcRoutine, PVOID ApcContext,
                                 xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG FsControlCode, PVOID InputBuffer,
                                 ULONG InputBufferLength, PVOID OutputBuffer, ULONG OutputBufferLength);

// Async I/O completion (src/io_apc.cpp, spec M3a §4.6)
//   NtUserIoApcDispatcher: XAPI's ReadFileEx (xapi__FUN_00146375) passes the thunk slot's value [0x001C3FC8] as the
//   ApcRoutine of NtReadFile (0x00146397), the caller's completion routine as ApcContext, and the caller's OVERLAPPED
//   as IoStatusBlock (OVERLAPPED.Internal/InternalHigh are the IO_STATUS_BLOCK). The kernel runs it as a user APC
//   during the thread's next alertable wait (CRI's SleepEx(0, TRUE)-style waits at 0x00140567, 0x00140BF4).
void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG Reserved);

// ---- Time (src/ke_time.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall:
//   KeDelayExecutionThread: Sleep (xapi__FUN_00145C28, 0x00145C28) pushes Interval, Alertable, WaitMode (1) and
//     calls through the thunk at 0x001C3FB0. It builds 0x80000000_00000000 (INT64_MIN) at 0x00145C43 for INFINITE.
//   KeQuerySystemTime: xapi__FUN_00146F4B (0x00146F4B) and others push one pointer.
//   KeQueryInterruptTime: no arguments; the caller at 0x001BF771 reads the 64-bit result from EAX and EDX.
//   KeStallExecutionProcessor: 0x001A1BD5 pushes 0x2710 (10000 microseconds), one argument.
void XBOXAPI KeQuerySystemTime(xmem::GuestPtr<LARGE_INTEGER> CurrentTime);
uint64_t XBOXAPI KeQueryInterruptTime();   // 64-bit result in EDX:EAX
NTSTATUS XBOXAPI KeDelayExecutionThread(KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                        xmem::GuestPtr<LARGE_INTEGER> Interval);
void XBOXAPI KeStallExecutionProcessor(ULONG MicroSeconds);

// ---- DPCs and timers (src/ke_timer_dpc.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall:
//   KeInitializeDpc: 0x0014B44B pushes DeferredContext (0), DeferredRoutine (0x0014B439), Dpc (0x0027DC80).
//   KeInsertQueueDpc: 0x001A2665..0x001A2670 pushes SystemArgument2 (0), SystemArgument1 (0), Dpc.
//   KeRemoveQueueDpc, KeCancelTimer: one pointer (0x001A213F, 0x001A2132).
//   KeInitializeTimerEx: 0x0014B44B pushes Type (0) and Timer (0x0027DCA0).
//   KeSetTimer: 0x001A215F pushes four dwords: Dpc, DueTime high ([EAX+0x1C]), DueTime low ([EAX+0x18]), Timer. The
//     64-bit DueTime is passed by value, so the callee pops 16 bytes (RET 0x10), which is what a stdcall function
//     taking (KTIMER*, LARGE_INTEGER, KDPC*) does. 0x001BF7E7 pushes the constant -1000000 (100 ms relative).
void XBOXAPI KeInitializeDpc(xmem::GuestPtr<KDPC> Dpc, PKDEFERRED_ROUTINE DeferredRoutine, PVOID DeferredContext);
BOOLEAN XBOXAPI KeInsertQueueDpc(xmem::GuestPtr<KDPC> Dpc, PVOID SystemArgument1, PVOID SystemArgument2);
BOOLEAN XBOXAPI KeRemoveQueueDpc(xmem::GuestPtr<KDPC> Dpc);
void XBOXAPI KeInitializeTimerEx(xmem::GuestPtr<KTIMER> Timer, ULONG Type);
// DueTime is passed by value: two dwords.
BOOLEAN XBOXAPI KeSetTimer(xmem::GuestPtr<KTIMER> Timer, LARGE_INTEGER DueTime, xmem::GuestPtr<KDPC> Dpc);
BOOLEAN XBOXAPI KeCancelTimer(xmem::GuestPtr<KTIMER> Timer);

// ---- Settings and HAL (src/ex_settings.cpp, src/hal.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall:
//   ExQueryNonVolatileSetting: XAPI's wrapper xapi__FUN_001473BC (0x001473BC) at 0x001473CF pushes 0 (ResultLength,
//     which may therefore be NULL), 4 (ValueLength), &value, &type, 0xA (XC_PARENTAL_CONTROL_GAMES); a negative result
//     gives 0. The call goes through the stub at 0x0014B78E (jmp [0x001C4038]).
//   HalReturnToFirmware: XapiBootToDash (0x0014ADA3) at 0x0014AE01: push 4; call [0x001C4050]; int3. Also
//     xapi__FUN_001474ED (XLaunchNewImage's tail) at 0x00147521: push 2. One argument, never returns.
//   HalInitiateShutdown: the deferred routine at 0x0014B439 (the DPC XAPI registers with KeInitializeDpc) calls
//     [0x001C40C0] at 0x0014B442 with nothing pushed.
//   HalIsResetOrShutdownPending: FUN_001BF632 (0x001BF632) at 0x001BF647: call [0x001C40B4];
//     TEST AL,AL. No arguments.
//   HalRegisterShutdownNotification: FUN_00194EEF (D3D code) at 0x00195080: push 0 (Register);
//     push &registration (this + 0x1A0); call [0x001C40D8].
NTSTATUS XBOXAPI ExQueryNonVolatileSetting(ULONG ValueIndex, xmem::GuestPtr<ULONG> Type, PVOID Value, ULONG ValueLength,
                                           xmem::GuestPtr<ULONG> ResultLength);
void XBOXAPI HalReturnToFirmware(ULONG Routine);
void XBOXAPI HalInitiateShutdown();
BOOLEAN XBOXAPI HalIsResetOrShutdownPending();
void XBOXAPI HalRegisterShutdownNotification(PVOID ShutdownRegistration, BOOLEAN Register);

// ---- Rtl (src/rtl.cpp, src/rtl_critical_section.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall:
//   RtlInitAnsiString: FUN_0014B3B1 (0x0014B3B1) at 0x0014B3C2 pushes the source, then &destination.
//   RtlEqualString: FUN_0014B6C4 (0x0014B6C4) at 0x0014B702 pushes 1 (CaseInSensitive), &String2, &String1; the
//     result is tested with TEST AL,AL.
//   RtlCompareMemoryUlong: the heap code xapi__FUN_00148A3C (0x00148A3C) at 0x00148B54 pushes 0xFEEEFEEE (Pattern),
//     the length, then the pointer (it checks freed memory for the fill pattern).
//   RtlTimeToTimeFields / RtlTimeFieldsToTime: xapi__FUN_00147750 (0x00147750, 0x0014776C) pushes &TIME_FIELDS, then
//     &time (so the arguments are Time, TimeFields); xapi__FUN_001477BB (0x001477BB, 0x00147803) pushes &time, then
//     &TIME_FIELDS (TimeFields, Time) and tests AL; FALSE makes it set STATUS_INVALID_PARAMETER.
//   RtlNtStatusToDosError: XapiSetLastNTError (0x00146457) at 0x0014645B: push status; call [0x001C3FD4]; the
//     result is stored as the thread's last error.
//   RtlInitializeCriticalSection / RtlEnterCriticalSection / RtlLeaveCriticalSection: one pointer each. The heap
//     code xapi__FUN_001493B8 initializes its lock at 0x00149734; XapiCallThreadNotifyRoutines (0x00147C6B)
//     enters at 0x00147C74 and leaves at 0x00147C97, with the section at 0x0022DFB0.
void XBOXAPI RtlInitAnsiString(xmem::GuestPtr<ANSI_STRING> DestinationString, xmem::GuestPtr<const char> SourceString);
BOOLEAN XBOXAPI RtlEqualString(xmem::GuestPtr<const STRING> String1, xmem::GuestPtr<const STRING> String2,
                               BOOLEAN CaseInSensitive);
SIZE_T XBOXAPI RtlCompareMemoryUlong(PVOID Source, SIZE_T Length, ULONG Pattern);
void XBOXAPI RtlTimeToTimeFields(xmem::GuestPtr<const LARGE_INTEGER> Time, xmem::GuestPtr<TIME_FIELDS> TimeFields);
BOOLEAN XBOXAPI RtlTimeFieldsToTime(xmem::GuestPtr<const TIME_FIELDS> TimeFields, xmem::GuestPtr<LARGE_INTEGER> Time);
ULONG XBOXAPI RtlNtStatusToDosError(NTSTATUS Status);
void XBOXAPI RtlInitializeCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection);
void XBOXAPI RtlEnterCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection);
void XBOXAPI RtlLeaveCriticalSection(xmem::GuestPtr<RTL_CRITICAL_SECTION> CriticalSection);

// ---- SHA-1 (src/xc_sha1.cpp) ----
// Checked in Ghidra (default.xbe), all stdcall, from XAPI's XCalculateSignature code. The stubs are one-instruction
// jumps at 0x0014B77C (XcSHAUpdate), 0x0014B782 (XcSHAInit) and 0x0014B788 (XcSHAFinal):
//   XcSHAInit: xapi__FUN_00146A43 (0x00146A43) at 0x00146A8E pushes the context.
//   XcSHAUpdate: the same function at 0x00146A9C pushes 0x40 (Length), the buffer, the context.
//   XcSHAFinal: xapi__FUN_00146AA5 (0x00146AA5) at 0x00146AF1 pushes a 20-byte digest buffer (EBP-0x14), then the
//     context.
//   The context is the SHA state XAPI reserves inside the 0x7C-byte block XCalculateSignatureBegin
//     (xapi__FUN_00146B52, 0x00146B52) allocates: 4 bytes of flags, 4 of key pointer, then the context at +8, so
//     0x74 = 116 bytes, exactly the XDK's A_SHA_CTX.
void XBOXAPI XcSHAInit(xmem::GuestPtr<UCHAR> Context);
void XBOXAPI XcSHAUpdate(xmem::GuestPtr<UCHAR> Context, xmem::GuestPtr<UCHAR> Input, ULONG Length);
void XBOXAPI XcSHAFinal(xmem::GuestPtr<UCHAR> Context, xmem::GuestPtr<UCHAR> Digest);

// ---- XBE sections (src/xe_section.cpp) ----
// Checked in Ghidra (default.xbe), both stdcall with one pointer argument, the XBE_SECTION_HEADER of the section:
//   XeLoadSection: FUN_0014B72B (0x0014B72B; RET 4) pushes its argument at 0x0014B730, calls [0x001C40C8] and, when
//     the result is not negative, returns [section + 4] (VirtualAddress). A negative result goes to
//     XapiSetLastNTError (0x00146457) and the function returns 0. Callers: XapiMapLetterToDirectory (0x0014AC4D, only
//     for "$$XTINFO", which this XBE lacks) and xapi__FUN_0014A933 (load at 0x0014A9CC, unload at 0x0014A9F7), which
//     XapiMapLetterToDirectory calls for "$$XTIMAGE" (0x0014ACFB) and "$$XSIMAGE" (0x0014AD1E).
//   XeUnloadSection: FUN_0014B74C (0x0014B74C; RET 4) pushes its argument and calls [0x001C40CC]; negative results go
//     to XapiSetLastNTError the same way.
NTSTATUS XBOXAPI XeLoadSection(xmem::GuestPtr<XBE_SECTION_HEADER> Section);
NTSTATUS XBOXAPI XeUnloadSection(xmem::GuestPtr<XBE_SECTION_HEADER> Section);

// ---- TV encoder (src/av.cpp) ----
// Checked in Ghidra (default.xbe): stdcall with four arguments (RegisterBase, Option, Param, Result*), slot 0x001C4100;
// every call site pushes four values and does not clean the stack. Eight call sites, none of which reads EAX
// afterwards (the XDK prototype is VOID; the NTSTATUS here is only visible to host tests):
//   0x001935D3 CMiniport_GetDisplayCapabilities (NULL, 6, 0, &cache 0x0019DEC0)
//   0x0018CED8 D3DDevice_SetFlickerFilter       (device+0x2268, 0xB, filter, 0)
//   0x0018CF31 D3DDevice_SetSoftDisplayFilter   (device+0x2268, 0xE, enable, 0)
//   0x00191A9D CDevice_FreeFrameBuffers         (register base, 9, 1, 0)
//   0x00194F0E FUN_00194EEF                     (register base, 9, 1, 0)
//   0x001986FA FUN_00198670                     (register base, 0xB, 0, 0)
//   0x0019870F FUN_00198670                     (register base, 0xF, 0, &local; the local is read back at 0x00198717)
//   0x0019876A FUN_00198670                     (register base, 9, 0, 0)
// Only option 6 is answered; the others return STATUS_NOT_IMPLEMENTED, zero *Result and warn once (M2-D7).
NTSTATUS XBOXAPI AvSendTVEncoderOption(PVOID RegisterBase, ULONG Option, ULONG Param, xmem::GuestPtr<ULONG> Result);

#if defined(_M_IX86)
// ---- SEH, forwarded to ntdll (src/x86/rtl_seh.cpp) ----
// Checked in Ghidra (default.xbe), both stdcall:
//   RtlRaiseException: XAPI's RaiseException (0x00147DF8) at 0x00147E43 pushes &record, a 0x50-byte
//     EXCEPTION_RECORD it builds (code, flags, NULL chain, address, count, up to 15 parameters).
//   RtlUnwind: __global_unwind2 (0x0017C2F8; the call at 0x0017C30B goes through the stub at 0x0018694A, a
//     jmp [0x001C4138]) pushes 0 (ReturnValue), 0 (ExceptionRecord), the target IP, then the target frame.
void XBOXAPI RtlUnwind(PVOID TargetFrame, PVOID TargetIp, PVOID ExceptionRecord, PVOID ReturnValue);
void XBOXAPI RtlRaiseException(PVOID ExceptionRecord);
#endif

}  // namespace xkrnl
