// Kernel functions the decompiled XAPI names that our kernel library does not have: each ends the run by name.
// None is called by the game's own units (JSRF, MUSASHI, CRI call no XAPI function that reaches one); each comment
// is the XAPI function that does. Signatures follow XDK/Xapi/*.c, with 32-bit types for handles and pointers.
#include <cstdint>

#include "unimplemented.h"

#define JET2_STOP(result, name, ...) \
    extern "C" result name(__VA_ARGS__) { jet2_unimplemented(#name); }

using NTSTATUS = int32_t;
using HANDLE = void *;

// filemisc.c XSetFileCacheSize / XGetFileCacheSize
JET2_STOP(NTSTATUS, FscSetCacheSize, uint32_t)
JET2_STOP(uint32_t, FscGetCacheSize, void)
// virtual.c GlobalMemoryStatus
JET2_STOP(NTSTATUS, MmQueryStatistics, void *)
// filemisc.c GetFileAttributesA / GetFileAttributesExA and XGetDisplayBlocks
JET2_STOP(NTSTATUS, NtQueryFullAttributesFile, void *, void *)
// handle.c DuplicateHandle
JET2_STOP(NTSTATUS, NtDuplicateObject, HANDLE, HANDLE *, uint32_t)
// synch.c CreateSemaphoreA / ReleaseSemaphore / CreateMutexA / ReleaseMutex / PulseEvent / SignalObjectAndWait
JET2_STOP(NTSTATUS, NtCreateSemaphore, HANDLE *, void *, int32_t, int32_t)
JET2_STOP(NTSTATUS, NtReleaseSemaphore, HANDLE, int32_t, int32_t *)
JET2_STOP(NTSTATUS, NtCreateMutant, HANDLE *, void *, uint8_t)
JET2_STOP(NTSTATUS, NtReleaseMutant, HANDLE, int32_t *)
JET2_STOP(NTSTATUS, NtPulseEvent, HANDLE, int32_t *)
JET2_STOP(NTSTATUS, NtSignalAndWaitForSingleObjectEx, HANDLE, HANDLE, uint8_t, uint8_t, void *)
// synch.c waitable timers
JET2_STOP(NTSTATUS, NtCreateTimer, HANDLE *, void *, int32_t)
JET2_STOP(NTSTATUS, NtSetTimerEx, HANDLE, void *, void *, uint8_t, void *, uint8_t, int32_t, uint8_t *)
JET2_STOP(NTSTATUS, NtCancelTimer, HANDLE, uint8_t *)
// synch.c OpenEventA / OpenSemaphoreA / OpenMutexA / OpenWaitableTimerA
JET2_STOP(NTSTATUS, ObOpenObjectByName, void *, void *, void *, HANDLE *)
// error.c I/O completion ports
JET2_STOP(NTSTATUS, NtCreateIoCompletion, HANDLE *, uint32_t, void *, uint32_t)
JET2_STOP(NTSTATUS, NtSetIoCompletion, HANDLE, void *, void *, NTSTATUS, uint32_t)
JET2_STOP(NTSTATUS, NtRemoveIoCompletion, HANDLE, void **, void **, void *, void *)
// thread.c QueueUserAPC
JET2_STOP(NTSTATUS, NtQueueApcThread, HANDLE, void *, void *, void *, void *)
// filehops.c ReadFileScatter / WriteFileGather
JET2_STOP(NTSTATUS, NtReadFileScatter, HANDLE, HANDLE, void *, void *, void *, void *, uint32_t, void *)
JET2_STOP(NTSTATUS, NtWriteFileGather, HANDLE, HANDLE, void *, void *, void *, void *, uint32_t, void *)
// debug.c OutputDebugStringW (both need the kernel's pool for the converted string)
JET2_STOP(NTSTATUS, RtlUnicodeStringToAnsiString, void *, void *, uint8_t)
JET2_STOP(void, RtlFreeAnsiString, void *)
// heap.c (a corrupt heap, or HEAP_GENERATE_EXCEPTIONS) and thread.c RaiseException. The library raises exceptions
// only on the x86 host (xkrnl/functions.h); there is no SEH here.
JET2_STOP(void, RtlRaiseException, void *)
