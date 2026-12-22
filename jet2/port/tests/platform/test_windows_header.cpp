// The <windows.h> the platform layer supplies: the widths, layouts and constants Jet2's host and the game rely on.
#include <windows.h>

#include <mmsystem.h>
#include <process.h>
#include <winuser.h>

#include <cstddef>

#include "doctest.h"

TEST_CASE("Win32 integer widths are Windows' on every target") {
    CHECK(sizeof(BYTE) == 1);
    CHECK(sizeof(WORD) == 2);
    CHECK(sizeof(DWORD) == 4);
    CHECK(sizeof(LONG) == 4);
    CHECK(sizeof(ULONG) == 4);
    CHECK(sizeof(BOOL) == 4);
    CHECK(sizeof(HRESULT) == 4);
    CHECK(sizeof(LONGLONG) == 8);
    CHECK(sizeof(ULONG_PTR) == sizeof(void*));
    CHECK(sizeof(SIZE_T) == sizeof(void*));
    CHECK(sizeof(HANDLE) == sizeof(void*));
}

TEST_CASE("structures have the layouts the game and the host use") {
    // The XDK's critical section: the game reserves it inside its own objects (host/posix/windows.h keeps the order).
    CHECK(offsetof(CRITICAL_SECTION, LockCount) == sizeof(void*) + 3 * sizeof(ULONG_PTR));
    CHECK(offsetof(CRITICAL_SECTION, RecursionCount) == offsetof(CRITICAL_SECTION, LockCount) + 4);
    CHECK(sizeof(OVERLAPPED) == 2 * sizeof(ULONG_PTR) + 2 * sizeof(DWORD) + sizeof(HANDLE));
    CHECK(sizeof(SRWLOCK) == sizeof(void*));
    CHECK(sizeof(CONDITION_VARIABLE) == sizeof(void*));
    CHECK(sizeof(FILETIME) == 8);
    CHECK(sizeof(LARGE_INTEGER) == 8);
    CHECK(sizeof(GUID) == 16);
    CHECK(sizeof(BITMAPFILEHEADER) == 14);
    CHECK(sizeof(BITMAPINFOHEADER) == 40);
    CHECK(sizeof(WAVEFORMATEX) == 18);
}

TEST_CASE("constants the callers compare against") {
    CHECK(INFINITE == 0xFFFFFFFFu);
    CHECK(WAIT_OBJECT_0 == 0);
    CHECK(WAIT_ABANDONED == 0x80);
    CHECK(WAIT_IO_COMPLETION == 0xC0);
    CHECK(WAIT_TIMEOUT == 258);
    CHECK(WAIT_FAILED == 0xFFFFFFFFu);
    CHECK(STILL_ACTIVE == 259);
    CHECK(STATUS_PENDING == 0x103);
    CHECK(ERROR_IO_PENDING == 997);
    CHECK(ERROR_HANDLE_EOF == 38);
    CHECK(INVALID_HANDLE_VALUE == (HANDLE)(intptr_t)-1);
    CHECK(FILE_FLAG_OVERLAPPED == 0x40000000u);
    CHECK(FILE_FLAG_NO_BUFFERING == 0x20000000u);
    CHECK(VK_RETURN == 0x0D);
    CHECK(WAVE_FORMAT_PCM == 1);
}

TEST_CASE("word and byte macros") {
    CHECK(LOWORD(0x12345678u) == 0x5678);
    CHECK(HIWORD(0x12345678u) == 0x1234);
    CHECK(LOBYTE(0x1234) == 0x34);
    CHECK(HIBYTE(0x1234) == 0x12);
    CHECK(MAKELONG(0x5678, 0x1234) == 0x12345678);
}

TEST_CASE("interlocked operations return Windows' values") {
    volatile LONG value = 5;
    CHECK(InterlockedIncrement(&value) == 6);
    CHECK(InterlockedDecrement(&value) == 5);
    CHECK(InterlockedExchange(&value, 9) == 5);
    CHECK(InterlockedExchangeAdd(&value, 3) == 9);
    CHECK(value == 12);
    CHECK(InterlockedCompareExchange(&value, 1, 12) == 12);
    CHECK(InterlockedCompareExchange(&value, 7, 12) == 1);
    CHECK(value == 1);
    volatile LONG64 wide = 0x100000000ll;
    CHECK(InterlockedIncrement64(&wide) == 0x100000001ll);
    CHECK(InterlockedExchangeAdd64(&wide, 5) == 0x100000001ll);
    CHECK(wide == 0x100000006ll);
}
