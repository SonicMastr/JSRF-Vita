#include "xkrnl/exports.h"

#include <algorithm>
#include <iterator>

namespace xkrnl {
namespace {

constexpr ExportKind F = ExportKind::Function;
constexpr ExportKind D = ExportKind::Data;
constexpr CallConv S = CallConv::Stdcall;
constexpr CallConv Fc = CallConv::Fastcall;
constexpr CallConv C = CallConv::Cdecl;
constexpr CallConv X = CallConv::None;

// One row per kernel import of default.xbe (the 120 slots of the thunk table, spec §4), in ordinal order.
// Columns: ordinal, name, kind, calling convention, data size in bytes (data exports only).
// Calling conventions: __stdcall unless noted. The Kf*/Iof*/Obf* functions are __fastcall (arguments in
// ECX/EDX) and DbgPrint is __cdecl because it takes a variable argument list.
// Data sizes, from the XDK structure each export holds:
//   0x1C  OBJECT_TYPE (ExEventObjectType, PsThreadObjectType): 7 DWORD fields
//   8     XBOX_HARDWARE_INFO (XboxHardwareInfo)
//   16    one 16-byte key (XboxHDKey, XboxSignatureKey)
//   256   XboxAlternateSignatureKeys: 16 alternate keys x 16 bytes
//   4     everything else: a ULONG (KeTickCount, HalDiskCachePartitionCount, HalBootSMCVideoMode) or a
//         pointer (LaunchDataPage)
constexpr KernelExport kExports[] = {
    {1, "AvGetSavedDataAddress", F, S, 0},
    {2, "AvSendTVEncoderOption", F, S, 0},
    {3, "AvSetDisplayMode", F, S, 0},
    {4, "AvSetSavedDataAddress", F, S, 0},
    {8, "DbgPrint", F, C, 0},
    {14, "ExAllocatePool", F, S, 0},
    {15, "ExAllocatePoolWithTag", F, S, 0},
    {16, "ExEventObjectType", D, X, 0x1C},
    {17, "ExFreePool", F, S, 0},
    {23, "ExQueryPoolBlockSize", F, S, 0},
    {24, "ExQueryNonVolatileSetting", F, S, 0},
    {40, "HalDiskCachePartitionCount", D, X, 4},
    {44, "HalGetInterruptVector", F, S, 0},
    {46, "HalReadWritePCISpace", F, S, 0},
    {47, "HalRegisterShutdownNotification", F, S, 0},
    {49, "HalReturnToFirmware", F, S, 0},
    {65, "IoCreateDevice", F, S, 0},
    {67, "IoCreateSymbolicLink", F, S, 0},
    {69, "IoDeleteSymbolicLink", F, S, 0},
    {74, "IoInvalidDeviceRequest", F, S, 0},
    {81, "IoStartNextPacket", F, S, 0},
    {83, "IoStartPacket", F, S, 0},
    {87, "IofCompleteRequest", F, Fc, 0},
    {91, "IoDismountVolumeByName", F, S, 0},
    {95, "KeBugCheck", F, S, 0},
    {97, "KeCancelTimer", F, S, 0},
    {98, "KeConnectInterrupt", F, S, 0},
    {99, "KeDelayExecutionThread", F, S, 0},
    {100, "KeDisconnectInterrupt", F, S, 0},
    {107, "KeInitializeDpc", F, S, 0},
    {109, "KeInitializeInterrupt", F, S, 0},
    {113, "KeInitializeTimerEx", F, S, 0},
    {119, "KeInsertQueueDpc", F, S, 0},
    {124, "KeQueryBasePriorityThread", F, S, 0},
    {125, "KeQueryInterruptTime", F, S, 0},
    {128, "KeQuerySystemTime", F, S, 0},
    {129, "KeRaiseIrqlToDpcLevel", F, S, 0},
    {137, "KeRemoveQueueDpc", F, S, 0},
    {139, "KeRestoreFloatingPointState", F, S, 0},
    {142, "KeSaveFloatingPointState", F, S, 0},
    {143, "KeSetBasePriorityThread", F, S, 0},
    {144, "KeSetDisableBoostThread", F, S, 0},
    {145, "KeSetEvent", F, S, 0},
    {149, "KeSetTimer", F, S, 0},
    {151, "KeStallExecutionProcessor", F, S, 0},
    {153, "KeSynchronizeExecution", F, S, 0},
    {156, "KeTickCount", D, X, 4},
    {159, "KeWaitForSingleObject", F, S, 0},
    {160, "KfRaiseIrql", F, Fc, 0},
    {161, "KfLowerIrql", F, Fc, 0},
    {164, "LaunchDataPage", D, X, 4},
    {165, "MmAllocateContiguousMemory", F, S, 0},
    {166, "MmAllocateContiguousMemoryEx", F, S, 0},
    {167, "MmAllocateSystemMemory", F, S, 0},
    {168, "MmClaimGpuInstanceMemory", F, S, 0},
    {171, "MmFreeContiguousMemory", F, S, 0},
    {172, "MmFreeSystemMemory", F, S, 0},
    {173, "MmGetPhysicalAddress", F, S, 0},
    {175, "MmLockUnlockBufferPages", F, S, 0},
    {176, "MmLockUnlockPhysicalPage", F, S, 0},
    {178, "MmPersistContiguousMemory", F, S, 0},
    {179, "MmQueryAddressProtect", F, S, 0},
    {180, "MmQueryAllocationSize", F, S, 0},
    {182, "MmSetAddressProtect", F, S, 0},
    {184, "NtAllocateVirtualMemory", F, S, 0},
    {186, "NtClearEvent", F, S, 0},
    {187, "NtClose", F, S, 0},
    {189, "NtCreateEvent", F, S, 0},
    {190, "NtCreateFile", F, S, 0},
    {196, "NtDeviceIoControlFile", F, S, 0},
    {198, "NtFlushBuffersFile", F, S, 0},
    {199, "NtFreeVirtualMemory", F, S, 0},
    {200, "NtFsControlFile", F, S, 0},
    {202, "NtOpenFile", F, S, 0},
    {203, "NtOpenSymbolicLinkObject", F, S, 0},
    {204, "NtProtectVirtualMemory", F, S, 0},
    {207, "NtQueryDirectoryFile", F, S, 0},
    {211, "NtQueryInformationFile", F, S, 0},
    {215, "NtQuerySymbolicLinkObject", F, S, 0},
    {217, "NtQueryVirtualMemory", F, S, 0},
    {218, "NtQueryVolumeInformationFile", F, S, 0},
    {219, "NtReadFile", F, S, 0},
    {224, "NtResumeThread", F, S, 0},
    {225, "NtSetEvent", F, S, 0},
    {226, "NtSetInformationFile", F, S, 0},
    {231, "NtSuspendThread", F, S, 0},
    {232, "NtUserIoApcDispatcher", F, S, 0},
    {233, "NtWaitForSingleObject", F, S, 0},
    {234, "NtWaitForSingleObjectEx", F, S, 0},
    {235, "NtWaitForMultipleObjectsEx", F, S, 0},
    {236, "NtWriteFile", F, S, 0},
    {246, "ObReferenceObjectByHandle", F, S, 0},
    {250, "ObfDereferenceObject", F, Fc, 0},
    {255, "PsCreateSystemThreadEx", F, S, 0},
    {258, "PsTerminateSystemThread", F, S, 0},
    {259, "PsThreadObjectType", D, X, 0x1C},
    {269, "RtlCompareMemoryUlong", F, S, 0},
    {277, "RtlEnterCriticalSection", F, S, 0},
    {279, "RtlEqualString", F, S, 0},
    {289, "RtlInitAnsiString", F, S, 0},
    {291, "RtlInitializeCriticalSection", F, S, 0},
    {294, "RtlLeaveCriticalSection", F, S, 0},
    {301, "RtlNtStatusToDosError", F, S, 0},
    {302, "RtlRaiseException", F, S, 0},
    {304, "RtlTimeFieldsToTime", F, S, 0},
    {305, "RtlTimeToTimeFields", F, S, 0},
    {312, "RtlUnwind", F, S, 0},
    {322, "XboxHardwareInfo", D, X, 8},
    {323, "XboxHDKey", D, X, 16},
    {325, "XboxSignatureKey", D, X, 16},
    {327, "XeLoadSection", F, S, 0},
    {328, "XeUnloadSection", F, S, 0},
    {335, "XcSHAInit", F, S, 0},
    {336, "XcSHAUpdate", F, S, 0},
    {337, "XcSHAFinal", F, S, 0},
    {354, "XboxAlternateSignatureKeys", D, X, 256},
    {356, "HalBootSMCVideoMode", D, X, 4},
    {358, "HalIsResetOrShutdownPending", F, S, 0},
    {359, "IoMarkIrpMustComplete", F, S, 0},
    {360, "HalInitiateShutdown", F, S, 0},
};

}  // namespace

ExportTable kernel_exports() {
    return {kExports, std::size(kExports)};
}

const KernelExport* find_kernel_export(uint32_t ordinal) {
    // kExports is sorted by ordinal (checked by the unit test), so a binary search finds the first entry
    // with ordinal >= the requested one; it is a match only if the ordinal is equal.
    const KernelExport* end = kExports + std::size(kExports);
    const KernelExport* it = std::lower_bound(kExports, end, ordinal,
        [](const KernelExport& e, uint32_t o) { return e.ordinal < o; });
    return (it != end && it->ordinal == ordinal) ? it : nullptr;
}

}  // namespace xkrnl
