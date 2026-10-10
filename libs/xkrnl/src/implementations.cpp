// The kernel functions xkrnl implements (spec M2 §3.3). The host registers each row; every other function import
// keeps its trap stub. Rows are grouped by function family and kept in ordinal order within a group.
#include "implementation_entry.h"
#include "xkrnl/functions.h"
#include "xkrnl/kernel.h"

namespace xkrnl {

const std::vector<Implementation>& implementations() {
    static const std::vector<Implementation> table = {
        // Objects, events, waits, IRQL (spec M2 §4.1, §4.2)
        detail::implementation_entry<&KeRaiseIrqlToDpcLevel>(129),
        detail::implementation_entry<&KeSetEvent>(145),
        detail::implementation_entry<&KeWaitForSingleObject>(159),
        detail::implementation_entry<&KfRaiseIrql>(160),
        detail::implementation_entry<&KfLowerIrql>(161),
        detail::implementation_entry<&NtClearEvent>(186),
        detail::implementation_entry<&NtClose>(187),
        detail::implementation_entry<&NtCreateEvent>(189),
        detail::implementation_entry<&NtSetEvent>(225),
        detail::implementation_entry<&NtWaitForSingleObject>(233),
        detail::implementation_entry<&NtWaitForSingleObjectEx>(234),
        detail::implementation_entry<&NtWaitForMultipleObjectsEx>(235),
        detail::implementation_entry<&ObReferenceObjectByHandle>(246),
        detail::implementation_entry<&ObfDereferenceObject>(250),
        // Threads (spec M2 §4.3)
        detail::implementation_entry<&KeQueryBasePriorityThread>(124),
        detail::implementation_entry<&KeSetBasePriorityThread>(143),
        detail::implementation_entry<&KeSetDisableBoostThread>(144),
        detail::implementation_entry<&NtResumeThread>(224),
        detail::implementation_entry<&NtSuspendThread>(231),
        detail::implementation_entry<&PsCreateSystemThreadEx>(255),
        detail::implementation_entry<&PsTerminateSystemThread>(258),
        // Memory and pool (spec M2 §4.4)
        detail::implementation_entry<&ExAllocatePool>(14),
        detail::implementation_entry<&ExAllocatePoolWithTag>(15),
        detail::implementation_entry<&ExFreePool>(17),
        detail::implementation_entry<&ExQueryPoolBlockSize>(23),
        detail::implementation_entry<&MmAllocateContiguousMemory>(165),
        detail::implementation_entry<&MmAllocateContiguousMemoryEx>(166),
        detail::implementation_entry<&MmAllocateSystemMemory>(167),
        detail::implementation_entry<&MmFreeContiguousMemory>(171),
        detail::implementation_entry<&MmFreeSystemMemory>(172),
        detail::implementation_entry<&MmGetPhysicalAddress>(173),
        detail::implementation_entry<&MmLockUnlockBufferPages>(175),
        detail::implementation_entry<&MmLockUnlockPhysicalPage>(176),
        detail::implementation_entry<&MmPersistContiguousMemory>(178),
        detail::implementation_entry<&MmQueryAddressProtect>(179),
        detail::implementation_entry<&MmQueryAllocationSize>(180),
        detail::implementation_entry<&MmSetAddressProtect>(182),
        detail::implementation_entry<&NtAllocateVirtualMemory>(184),
        detail::implementation_entry<&NtFreeVirtualMemory>(199),
        detail::implementation_entry<&NtProtectVirtualMemory>(204),
        detail::implementation_entry<&NtQueryVirtualMemory>(217),
        // Object namespace and files (spec M2 §4.5)
        detail::implementation_entry<&IoCreateSymbolicLink>(67),
        detail::implementation_entry<&IoDeleteSymbolicLink>(69),
        detail::implementation_entry<&NtCreateFile>(190),
        detail::implementation_entry<&NtFlushBuffersFile>(198),
        detail::implementation_entry<&NtOpenFile>(202),
        detail::implementation_entry<&NtOpenSymbolicLinkObject>(203),
        detail::implementation_entry<&NtQueryDirectoryFile>(207),
        detail::implementation_entry<&NtQueryInformationFile>(211),
        detail::implementation_entry<&NtQuerySymbolicLinkObject>(215),
        detail::implementation_entry<&NtQueryVolumeInformationFile>(218),
        detail::implementation_entry<&NtReadFile>(219),
        detail::implementation_entry<&NtSetInformationFile>(226),
        detail::implementation_entry<&NtWriteFile>(236),
        // Raw disk access (spec M2 §4.5, "Raw volumes")
        detail::implementation_entry<&NtDeviceIoControlFile>(196),
        detail::implementation_entry<&NtFsControlFile>(200),
        // Time, DPCs, timers (spec M2 §4.2, §4.6)
        detail::implementation_entry<&KeCancelTimer>(97),
        detail::implementation_entry<&KeDelayExecutionThread>(99),
        detail::implementation_entry<&KeInitializeDpc>(107),
        detail::implementation_entry<&KeInitializeTimerEx>(113),
        detail::implementation_entry<&KeInsertQueueDpc>(119),
        detail::implementation_entry<&KeQueryInterruptTime>(125),
        detail::implementation_entry<&KeQuerySystemTime>(128),
        detail::implementation_entry<&KeRemoveQueueDpc>(137),
        detail::implementation_entry<&KeSetTimer>(149),
        detail::implementation_entry<&KeStallExecutionProcessor>(151),
        // Settings, HAL, Rtl, Xc (spec M2 §4.6)
        detail::implementation_entry<&ExQueryNonVolatileSetting>(24),
        detail::implementation_entry<&HalRegisterShutdownNotification>(47),
        detail::implementation_entry<&HalReturnToFirmware>(49),
        detail::implementation_entry<&RtlCompareMemoryUlong>(269),
        detail::implementation_entry<&RtlEnterCriticalSection>(277),
        detail::implementation_entry<&RtlEqualString>(279),
        detail::implementation_entry<&RtlInitAnsiString>(289),
        detail::implementation_entry<&RtlInitializeCriticalSection>(291),
        detail::implementation_entry<&RtlLeaveCriticalSection>(294),
        detail::implementation_entry<&RtlNtStatusToDosError>(301),
        detail::implementation_entry<&RtlTimeFieldsToTime>(304),
        detail::implementation_entry<&RtlTimeToTimeFields>(305),
        detail::implementation_entry<&XcSHAInit>(335),
        detail::implementation_entry<&XcSHAUpdate>(336),
        detail::implementation_entry<&XcSHAFinal>(337),
        detail::implementation_entry<&HalIsResetOrShutdownPending>(358),
        detail::implementation_entry<&HalInitiateShutdown>(360),
        // Added while walking the boot path to the frontier trap (spec M2 §1, §7)
        detail::implementation_entry<&AvSendTVEncoderOption>(2),
        detail::implementation_entry<&XeLoadSection>(327),
        detail::implementation_entry<&XeUnloadSection>(328),
        // Async I/O completion (spec M3a §4.6)
        detail::implementation_entry<&NtUserIoApcDispatcher>(232),
#if defined(_M_IX86)
        // Forwarded to ntdll (src/x86/rtl_seh.cpp)
        detail::implementation_entry<&RtlRaiseException>(302),
        detail::implementation_entry<&RtlUnwind>(312),
#endif
    };
    return table;
}

}  // namespace xkrnl
