// NtUserIoApcDispatcher (ordinal 232, spec M3a §4.6): the APC routine XAPI's ReadFileEx passes to NtReadFile. It
// calls the caller's completion routine with a Win32 error, the byte count and the OVERLAPPED.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>

#include "io_constants.h"
#include "kernel_fixture.h"

using namespace xkrnl;

namespace {

struct Completion {
    int calls = 0;
    ULONG error = 0xFFFFFFFF;
    ULONG bytes = 0;
    void* overlapped = nullptr;
};
Completion g_completion;

// LPOVERLAPPED_COMPLETION_ROUTINE: VOID WINAPI (DWORD dwErrorCode, DWORD dwNumberOfBytesTransfered,
// LPOVERLAPPED lpOverlapped).
void XBOXAPI on_complete(ULONG error, ULONG bytes, void* overlapped) {
    ++g_completion.calls;
    g_completion.error = error;
    g_completion.bytes = bytes;
    g_completion.overlapped = overlapped;
}

}  // namespace

TEST_CASE("NtUserIoApcDispatcher passes success as error 0 with the byte count and the status block") {
    KernelFixture f;
    g_completion = {};
    IO_STATUS_BLOCK iosb{STATUS_SUCCESS, 123};
    NtUserIoApcDispatcher(reinterpret_cast<void*>(&on_complete), &iosb, 0);
    CHECK(g_completion.calls == 1);
    CHECK(g_completion.error == 0);
    CHECK(g_completion.bytes == 123);
    CHECK(g_completion.overlapped == &iosb);   // OVERLAPPED.Internal is at offset 0, so the block is the OVERLAPPED
}

TEST_CASE("NtUserIoApcDispatcher turns an error status into its Win32 error") {
    KernelFixture f;
    g_completion = {};
    IO_STATUS_BLOCK iosb{STATUS_END_OF_FILE, 0};
    NtUserIoApcDispatcher(reinterpret_cast<void*>(&on_complete), &iosb, 0);
    CHECK(g_completion.error == RtlNtStatusToDosError(STATUS_END_OF_FILE));
    CHECK(g_completion.error == 38);   // ERROR_HANDLE_EOF
}

TEST_CASE("NtReadFile with NtUserIoApcDispatcher completes through an alertable wait, as ReadFileEx does") {
    KernelFixture f;
    g_completion = {};
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    write_host_file(f.root / "data" / "Media" / "a.bin", "hello");
    XPath path("\\??\\D:\\Media\\a.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK open_iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, path.get(), &open_iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    char buffer[8] = {};
    IO_STATUS_BLOCK iosb{};   // plays the OVERLAPPED's Internal/InternalHigh
    LARGE_INTEGER offset{0};
    REQUIRE(NtReadFile(h, nullptr, &NtUserIoApcDispatcher, reinterpret_cast<void*>(&on_complete), &iosb, buffer, 5,
                       &offset) == STATUS_SUCCESS);
    CHECK(g_completion.calls == 0);   // queued: user APCs run only during an alertable wait
    LARGE_INTEGER interval = relative_ms(1);
    CHECK(KeDelayExecutionThread(kUserMode, TRUE, &interval) == STATUS_USER_APC);
    CHECK(g_completion.calls == 1);
    CHECK(g_completion.error == 0);
    CHECK(g_completion.bytes == 5);
    CHECK(std::memcmp(buffer, "hello", 5) == 0);
    NtClose(h);
}
