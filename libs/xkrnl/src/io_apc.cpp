// NtUserIoApcDispatcher (spec M3a §4.6): turns an I/O completion into the Win32-style call XAPI's ReadFileEx
// promised its caller. This mirrors the real kernel routine: CompletionRoutine(error, bytes, overlapped), where the
// error is 0 unless the status is an NT error (severity 3, 0xC0000000 and up), and the OVERLAPPED is the status
// block itself (CONTAINING_RECORD(IoStatusBlock, OVERLAPPED, Internal), and Internal is at offset 0).
#include "xkrnl/kernel.h"
#include "xkrnl/functions.h"
#include "xkrnl/status.h"

namespace xkrnl {
namespace {

bool is_nt_error(NTSTATUS status) {
    return (uint32_t(status) >> 30) == 3;   // NT_ERROR: the two severity bits are 11
}

}  // namespace

void XBOXAPI NtUserIoApcDispatcher(PVOID ApcContext, xmem::GuestPtr<IO_STATUS_BLOCK> IoStatusBlock, ULONG) {
    // ApcContext is the completion routine (XAPI's ReadFileEx, see above), an LPOVERLAPPED_COMPLETION_ROUTINE (XDK
    // winbase.h: VOID WINAPI (DWORD error, DWORD bytes, LPOVERLAPPED)). It runs through call_routine (spec M14-D6), on
    // the guest stack on a stack block (spec M4b-D13).
    const ULONG error = is_nt_error(IoStatusBlock->Status) ? RtlNtStatusToDosError(IoStatusBlock->Status) : 0;
    const uint32_t args[3] = {error, IoStatusBlock->Information, IoStatusBlock.address()};
    call_routine(ApcContext, args, 3);
}

}  // namespace xkrnl
