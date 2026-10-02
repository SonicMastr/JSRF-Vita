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
//     ExEventObjectType and PsThreadObjectType must be the kernel's own OBJECT_TYPE addresses (ruling R3).
//   ObfDereferenceObject: same function, 0x00147CF8: mov ecx, <the object pointer>;
//     call [0x001C4030] (fastcall, object in ECX).
NTSTATUS XBOXAPI NtClose(HANDLE Handle);
NTSTATUS XBOXAPI ObReferenceObjectByHandle(HANDLE Handle, OBJECT_TYPE* ObjectType, PVOID* ReturnedObject);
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
NTSTATUS XBOXAPI NtCreateEvent(HANDLE* EventHandle, OBJECT_ATTRIBUTES* ObjectAttributes, ULONG EventType,
                               BOOLEAN InitialState);
NTSTATUS XBOXAPI NtSetEvent(HANDLE EventHandle, LONG* PreviousState);
NTSTATUS XBOXAPI NtClearEvent(HANDLE EventHandle);
LONG XBOXAPI KeSetEvent(KEVENT* Event, LONG Increment, BOOLEAN Wait);
NTSTATUS XBOXAPI KeWaitForSingleObject(PVOID Object, ULONG WaitReason, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                       LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObject(HANDLE Handle, BOOLEAN Alertable, LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForSingleObjectEx(HANDLE Handle, KPROCESSOR_MODE WaitMode, BOOLEAN Alertable,
                                         LARGE_INTEGER* Timeout);
NTSTATUS XBOXAPI NtWaitForMultipleObjectsEx(ULONG Count, HANDLE* Handles, ULONG WaitType, KPROCESSOR_MODE WaitMode,
                                            BOOLEAN Alertable, LARGE_INTEGER* Timeout);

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
NTSTATUS XBOXAPI PsCreateSystemThreadEx(HANDLE* ThreadHandle, ULONG ThreadExtensionSize, ULONG KernelStackSize,
                                        ULONG TlsDataSize, HANDLE* ThreadId, PKSTART_ROUTINE StartRoutine,
                                        PVOID StartContext, BOOLEAN CreateSuspended, BOOLEAN DebuggerThread,
                                        PKSYSTEM_ROUTINE SystemRoutine);
void XBOXAPI PsTerminateSystemThread(NTSTATUS ExitStatus);   // never returns
NTSTATUS XBOXAPI NtSuspendThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount);
NTSTATUS XBOXAPI NtResumeThread(HANDLE ThreadHandle, ULONG* PreviousSuspendCount);
LONG XBOXAPI KeSetBasePriorityThread(PVOID Thread, LONG Increment);   // returns the old increment
LONG XBOXAPI KeQueryBasePriorityThread(PVOID Thread);
ULONG XBOXAPI KeSetDisableBoostThread(PVOID Thread, ULONG Disable);   // returns the old value

}  // namespace xkrnl
