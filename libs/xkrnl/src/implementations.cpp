// The kernel functions xkrnl implements (spec M2 §3.3). The host registers each row; every other function import
// keeps its trap stub. Rows are grouped by function family and kept in ordinal order within a group.
#include "implementation_entry.h"
#include "xkrnl/functions.h"
#include "xkrnl/kernel.h"

namespace xkrnl {

const std::vector<Implementation>& implementations() {
    static const std::vector<Implementation> table = {
        // Objects, events, waits, IRQL (spec M2 §4.1, §4.2)
        detail::implementation_entry(129, &KeRaiseIrqlToDpcLevel),
        detail::implementation_entry(145, &KeSetEvent),
        detail::implementation_entry(159, &KeWaitForSingleObject),
        detail::implementation_entry(160, &KfRaiseIrql),
        detail::implementation_entry(161, &KfLowerIrql),
        detail::implementation_entry(186, &NtClearEvent),
        detail::implementation_entry(187, &NtClose),
        detail::implementation_entry(189, &NtCreateEvent),
        detail::implementation_entry(225, &NtSetEvent),
        detail::implementation_entry(233, &NtWaitForSingleObject),
        detail::implementation_entry(234, &NtWaitForSingleObjectEx),
        detail::implementation_entry(235, &NtWaitForMultipleObjectsEx),
        detail::implementation_entry(246, &ObReferenceObjectByHandle),
        detail::implementation_entry(250, &ObfDereferenceObject),
        // Threads (spec M2 §4.3)
        detail::implementation_entry(124, &KeQueryBasePriorityThread),
        detail::implementation_entry(143, &KeSetBasePriorityThread),
        detail::implementation_entry(144, &KeSetDisableBoostThread),
        detail::implementation_entry(224, &NtResumeThread),
        detail::implementation_entry(231, &NtSuspendThread),
        detail::implementation_entry(255, &PsCreateSystemThreadEx),
        detail::implementation_entry(258, &PsTerminateSystemThread),
        // Memory and pool (spec M2 §4.4)
        detail::implementation_entry(14, &ExAllocatePool),
        detail::implementation_entry(15, &ExAllocatePoolWithTag),
        detail::implementation_entry(17, &ExFreePool),
        detail::implementation_entry(23, &ExQueryPoolBlockSize),
        detail::implementation_entry(165, &MmAllocateContiguousMemory),
        detail::implementation_entry(166, &MmAllocateContiguousMemoryEx),
        detail::implementation_entry(167, &MmAllocateSystemMemory),
        detail::implementation_entry(171, &MmFreeContiguousMemory),
        detail::implementation_entry(172, &MmFreeSystemMemory),
        detail::implementation_entry(173, &MmGetPhysicalAddress),
        detail::implementation_entry(175, &MmLockUnlockBufferPages),
        detail::implementation_entry(176, &MmLockUnlockPhysicalPage),
        detail::implementation_entry(178, &MmPersistContiguousMemory),
        detail::implementation_entry(179, &MmQueryAddressProtect),
        detail::implementation_entry(180, &MmQueryAllocationSize),
        detail::implementation_entry(182, &MmSetAddressProtect),
        detail::implementation_entry(184, &NtAllocateVirtualMemory),
        detail::implementation_entry(199, &NtFreeVirtualMemory),
        detail::implementation_entry(204, &NtProtectVirtualMemory),
        detail::implementation_entry(217, &NtQueryVirtualMemory),
        // Object namespace and files (spec M2 §4.5)
        detail::implementation_entry(67, &IoCreateSymbolicLink),
        detail::implementation_entry(69, &IoDeleteSymbolicLink),
        detail::implementation_entry(190, &NtCreateFile),
        detail::implementation_entry(198, &NtFlushBuffersFile),
        detail::implementation_entry(202, &NtOpenFile),
        detail::implementation_entry(203, &NtOpenSymbolicLinkObject),
        detail::implementation_entry(207, &NtQueryDirectoryFile),
        detail::implementation_entry(211, &NtQueryInformationFile),
        detail::implementation_entry(215, &NtQuerySymbolicLinkObject),
        detail::implementation_entry(218, &NtQueryVolumeInformationFile),
        detail::implementation_entry(219, &NtReadFile),
        detail::implementation_entry(226, &NtSetInformationFile),
        detail::implementation_entry(236, &NtWriteFile),
        // Raw disk access (spec M2 §4.5, "Raw volumes")
        detail::implementation_entry(196, &NtDeviceIoControlFile),
        detail::implementation_entry(200, &NtFsControlFile),
        // Time, DPCs, timers (spec M2 §4.2, §4.6)
        detail::implementation_entry(97, &KeCancelTimer),
        detail::implementation_entry(99, &KeDelayExecutionThread),
        detail::implementation_entry(107, &KeInitializeDpc),
        detail::implementation_entry(113, &KeInitializeTimerEx),
        detail::implementation_entry(119, &KeInsertQueueDpc),
        detail::implementation_entry(125, &KeQueryInterruptTime),
        detail::implementation_entry(128, &KeQuerySystemTime),
        detail::implementation_entry(137, &KeRemoveQueueDpc),
        detail::implementation_entry(149, &KeSetTimer),
        detail::implementation_entry(151, &KeStallExecutionProcessor),
        // Settings, HAL, Rtl, Xc (spec M2 §4.6)
        detail::implementation_entry(24, &ExQueryNonVolatileSetting),
        detail::implementation_entry(47, &HalRegisterShutdownNotification),
        detail::implementation_entry(49, &HalReturnToFirmware),
        detail::implementation_entry(269, &RtlCompareMemoryUlong),
        detail::implementation_entry(277, &RtlEnterCriticalSection),
        detail::implementation_entry(279, &RtlEqualString),
        detail::implementation_entry(289, &RtlInitAnsiString),
        detail::implementation_entry(291, &RtlInitializeCriticalSection),
        detail::implementation_entry(294, &RtlLeaveCriticalSection),
        detail::implementation_entry(301, &RtlNtStatusToDosError),
        detail::implementation_entry(304, &RtlTimeFieldsToTime),
        detail::implementation_entry(305, &RtlTimeToTimeFields),
        detail::implementation_entry(335, &XcSHAInit),
        detail::implementation_entry(336, &XcSHAUpdate),
        detail::implementation_entry(337, &XcSHAFinal),
        detail::implementation_entry(358, &HalIsResetOrShutdownPending),
        detail::implementation_entry(360, &HalInitiateShutdown),
        // Added while walking the boot path to the frontier trap (spec M2 §1, §7)
        detail::implementation_entry(2, &AvSendTVEncoderOption),
        detail::implementation_entry(327, &XeLoadSection),
        detail::implementation_entry(328, &XeUnloadSection),
        // Async I/O completion (spec M3a §4.6)
        detail::implementation_entry(232, &NtUserIoApcDispatcher),
#if defined(_M_IX86)
        // Forwarded to ntdll (src/x86/rtl_seh.cpp)
        detail::implementation_entry(302, &RtlRaiseException),
        detail::implementation_entry(312, &RtlUnwind),
#endif
    };
    return table;
}

}  // namespace xkrnl
