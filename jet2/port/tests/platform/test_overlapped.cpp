// Overlapped reads and writes: the I/O worker, completion order, events, completion routines and EOF.
#include <windows.h>

#include <string>
#include <vector>

#include "doctest.h"
#include "pc/os_std.h"
#include "temp_tree.h"

using test_support::TempTree;

namespace {

HANDLE open_overlapped(const wchar_t* path, DWORD access = GENERIC_READ, DWORD disposition = OPEN_EXISTING) {
    return CreateFileW(path, access, FILE_SHARE_READ, nullptr, disposition, FILE_FLAG_OVERLAPPED, nullptr);
}

// Makes the worker's reads and writes slow, so that what is in flight can be seen.
struct SlowDisk {
    explicit SlowDisk(unsigned us) { jet2::os::set_io_delay(us); }
    ~SlowDisk() { jet2::os::set_io_delay(0); }
};

struct Completion {
    DWORD error, bytes;
    OVERLAPPED* overlapped;
};
std::vector<Completion> g_completions;

void completed(DWORD error, DWORD bytes, OVERLAPPED* overlapped) {
    g_completions.push_back({error, bytes, overlapped});
}

}  // namespace

TEST_CASE("an overlapped read is pending, then readable through the OVERLAPPED") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open_overlapped(L"T:\\data");
    REQUIRE(file != INVALID_HANDLE_VALUE);
    SlowDisk slow(20000);
    char buffer[16] = {};
    OVERLAPPED at{};
    at.Offset = 2;
    DWORD got = 99;
    CHECK(ReadFile(file, buffer, 16, &got, &at) == FALSE);
    CHECK(GetLastError() == ERROR_IO_PENDING);
    CHECK_FALSE(HasOverlappedIoCompleted(&at));
    CHECK(GetOverlappedResult(file, &at, &got, FALSE) == FALSE);
    CHECK(GetLastError() == ERROR_IO_INCOMPLETE);
    // The game polls Internal (FileTypeReaders.cpp).
    while (!HasOverlappedIoCompleted(&at)) Sleep(1);
    CHECK(at.InternalHigh == 8);
    CHECK(std::string(buffer, 8) == "23456789");
    CHECK(GetOverlappedResult(file, &at, &got, FALSE) == TRUE);
    CHECK(got == 8);
    CloseHandle(file);
}

TEST_CASE("GetOverlappedResult waits, and the event is set") {
    TempTree tree;
    tree.write("save/data", "abc");
    HANDLE file = open_overlapped(L"T:\\data");
    SlowDisk slow(20000);
    char buffer[3];
    OVERLAPPED at{};
    at.hEvent = CreateEventA(nullptr, TRUE, TRUE, nullptr);  // signalled: starting a read resets it
    CHECK(ReadFile(file, buffer, 3, nullptr, &at) == FALSE);
    CHECK(WaitForSingleObject(at.hEvent, 0) == WAIT_TIMEOUT);
    DWORD got = 0;
    CHECK(GetOverlappedResult(file, &at, &got, TRUE) == TRUE);
    CHECK(got == 3);
    CHECK(WaitForSingleObject(at.hEvent, 1000) == WAIT_OBJECT_0);
    CloseHandle(at.hEvent);
    CloseHandle(file);
}

TEST_CASE("past the end fails at once; an overlapped write extends the file") {
    TempTree tree;
    tree.write("save/data", "abc");
    HANDLE file = open_overlapped(L"T:\\data", GENERIC_READ | GENERIC_WRITE);
    char buffer[4];
    OVERLAPPED at{};
    at.Offset = 3;
    CHECK(ReadFile(file, buffer, 4, nullptr, &at) == FALSE);
    CHECK(GetLastError() == ERROR_HANDLE_EOF);
    CHECK(HasOverlappedIoCompleted(&at));

    OVERLAPPED out{};
    out.Offset = 3;
    CHECK(WriteFile(file, "def", 3, nullptr, &out) == FALSE);
    CHECK(GetLastError() == ERROR_IO_PENDING);
    DWORD written = 0;
    CHECK(GetOverlappedResult(file, &out, &written, TRUE) == TRUE);
    CHECK(written == 3);
    CloseHandle(file);
    CHECK(tree.read("save/data") == "abcdef");
}

TEST_CASE("ReadFileEx completion routines run in submission order, on the reading thread, in alertable waits") {
    TempTree tree;
    std::string text;
    for (int i = 0; i < 8; ++i) text += std::string(100, (char)('a' + i));
    tree.write("save/data", text);
    HANDLE file = open_overlapped(L"T:\\data");
    g_completions.clear();
    char buffers[8][100];
    OVERLAPPED at[8] = {};
    for (int i = 0; i < 8; ++i) {
        at[i].Offset = i * 100;
        at[i].hEvent = (HANDLE)(intptr_t)(1000 + i);  // the caller's own word (CAsyncFile stores `this` there)
        CHECK(ReadFileEx(file, buffers[i], 100, &at[i], completed) == TRUE);
        CHECK(GetLastError() == ERROR_SUCCESS);
    }
    while (g_completions.size() < 8) CHECK(SleepEx(1000, TRUE) == WAIT_IO_COMPLETION);
    for (int i = 0; i < 8; ++i) {
        CAPTURE(i);
        CHECK(g_completions[i].overlapped == &at[i]);
        CHECK(g_completions[i].error == ERROR_SUCCESS);
        CHECK(g_completions[i].bytes == 100);
        CHECK(buffers[i][99] == 'a' + i);
        CHECK(at[i].hEvent == (HANDLE)(intptr_t)(1000 + i));
    }
    CloseHandle(file);
}

TEST_CASE("SleepEx(0, TRUE) lets a read in flight finish without a spin") {
    TempTree tree;
    tree.write("save/data", "abc");
    HANDLE file = open_overlapped(L"T:\\data");
    g_completions.clear();
    SlowDisk slow(3000);
    char buffer[3];
    OVERLAPPED at{};
    CHECK(ReadFileEx(file, buffer, 3, &at, completed) == TRUE);
    const DWORD start = GetTickCount();
    int polls = 0;
    while (g_completions.empty() && GetTickCount() - start < 2000) {
        SleepEx(0, TRUE);
        ++polls;
    }
    CHECK(g_completions.size() == 1);
    CHECK(polls < 20);  // each waits up to 1 ms
    CloseHandle(file);
}

TEST_CASE("a request keeps the file open until it is done") {
    TempTree tree;
    tree.write("save/data", "abc");
    HANDLE file = open_overlapped(L"T:\\data");
    SlowDisk slow(20000);
    char buffer[3] = {};
    OVERLAPPED at{};
    CHECK(ReadFile(file, buffer, 3, nullptr, &at) == FALSE);
    CHECK(CloseHandle(file) == TRUE);
    while (!HasOverlappedIoCompleted(&at)) Sleep(1);
    CHECK(std::string(buffer, 3) == "abc");
}

TEST_CASE("ReadFileEx needs a file opened for overlapped I/O") {
    TempTree tree;
    tree.write("save/data", "abc");
    HANDLE file = CreateFileW(L"T:\\data", GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    char buffer[3];
    OVERLAPPED at{};
    CHECK(ReadFileEx(file, buffer, 3, &at, completed) == FALSE);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CloseHandle(file);
}
