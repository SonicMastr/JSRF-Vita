// NtUserIoApcDispatcher (spec M3a §4.6): turns an I/O completion into the Win32-style call XAPI's ReadFileEx
// promised its caller. This mirrors the real kernel routine: CompletionRoutine(error, bytes, overlapped), where the
// error is 0 unless the status is an NT error (severity 3, 0xC0000000 and up), and the OVERLAPPED is the status
// block itself (CONTAINING_RECORD(IoStatusBlock, OVERLAPPED, Internal), and Internal is at offset 0).
#include "stack_switch.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

// LPOVERLAPPED_COMPLETION_ROUTINE (XDK winbase.h): VOID WINAPI (DWORD, DWORD, LPOVERLAPPED).
using CompletionRoutine = void(XBOXAPI*)(ULONG error, ULONG bytes_transferred, PVOID overlapped);

bool is_nt_error(NTSTATUS status) {
    return (uint32_t(status) >> 30) == 3;   // NT_ERROR: the two severity bits are 11
}

}  // namespace

void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, IO_STATUS_BLOCK* IoStatusBlock, ULONG) {
    const auto completion = reinterpret_cast<CompletionRoutine>(ApcContext);
    const ULONG error = is_nt_error(IoStatusBlock->Status) ? RtlNtStatusToDosError(IoStatusBlock->Status) : 0;
    if (detail::on_thread_stacks()) {
        // Spec M4b-D13: the completion routine is guest code, so it runs on the guest stack.
        const uint32_t args[3] = {error, uint32_t(IoStatusBlock->Information), uint32_t(uintptr_t(IoStatusBlock))};
        detail::call_guest(reinterpret_cast<const void*>(completion), args, 3);
        return;
    }
    completion(error, ULONG(IoStatusBlock->Information), IoStatusBlock);
}

}  // namespace xkrnl
