// Files that are open when the console is suspended. On the Vita the system closes every file under ux0: then, and each
// call on it fails until it is opened again (os_files.h, file_gone); the game keeps its song open for as long as it
// plays, so without open_file.h the music ended at the first visit to the home screen.
#include <jet2_platform.h>
#include <windows.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "doctest.h"
#include "pc/os_std.h"
#include "temp_tree.h"

using test_support::TempTree;

namespace {

HANDLE open(const wchar_t* path, DWORD access, DWORD disposition, DWORD flags = 0) {
    return CreateFileW(path, access, FILE_SHARE_READ, nullptr, disposition, flags, nullptr);
}

std::string read_some(HANDLE file, DWORD bytes) {
    std::string text(bytes, '\0');
    DWORD got = 0;
    if (!ReadFile(file, &text[0], bytes, &got, nullptr)) return "failed";
    text.resize(got);
    return text;
}

struct Completion {
    DWORD error = 99, bytes = 0;
};
Completion g_completion;

void completed(DWORD error, DWORD bytes, OVERLAPPED*) { g_completion = {error, bytes}; }

}  // namespace

TEST_CASE("a file open during a suspend reads on where it was") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open(L"T:\\data", GENERIC_READ, OPEN_EXISTING);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    CHECK(read_some(file, 4) == "0123");
    jet2::os::lose_open_files();
    CHECK(read_some(file, 4) == "4567");
    jet2::os::lose_open_files();
    CHECK(GetFileSize(file, nullptr) == 10);
    jet2::os::lose_open_files();
    CHECK(SetFilePointer(file, -3, nullptr, FILE_END) == 7);
    CHECK(read_some(file, 9) == "789");
    CloseHandle(file);
}

// As CRI reads its streams (wxci.c): ReadFileEx, then SleepEx until the routine ran.
TEST_CASE("a stream's reads go on after a suspend") {
    TempTree tree;
    tree.write("save/song", "0123456789");
    HANDLE file = open(L"T:\\song", GENERIC_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    for (int suspends = 0; suspends < 3; ++suspends) {
        jet2::os::lose_open_files();
        char buffer[4] = {};
        OVERLAPPED at{};
        at.Offset = 6;
        g_completion = {};
        REQUIRE(ReadFileEx(file, buffer, 4, &at, completed));
        while (g_completion.error == 99) SleepEx(10, TRUE);
        CHECK(g_completion.error == ERROR_SUCCESS);
        CHECK(g_completion.bytes == 4);
        CHECK(std::string(buffer, 4) == "6789");
    }
    CloseHandle(file);
}

TEST_CASE("a file being written keeps what it has after a suspend") {
    TempTree tree;
    HANDLE file = open(L"T:\\out", GENERIC_WRITE, CREATE_ALWAYS);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    DWORD put = 0;
    CHECK(WriteFile(file, "before ", 7, &put, nullptr));
    jet2::os::lose_open_files();
    CHECK(WriteFile(file, "after!!", 7, &put, nullptr));
    CHECK(put == 7);
    jet2::os::lose_open_files();
    CHECK(FlushFileBuffers(file));
    jet2::os::lose_open_files();
    CHECK(SetFilePointer(file, 12, nullptr, FILE_BEGIN) == 12);
    CHECK(SetEndOfFile(file));
    CloseHandle(file);
    CHECK(tree.read("save/out") == "before after");
}

TEST_CASE("a file that is gone after the suspend fails its reads") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open(L"T:\\data", GENERIC_READ, OPEN_EXISTING);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    jet2::os::lose_open_files();
    remove(tree.path("save/data").c_str());
    char byte;
    DWORD got = 0;
    CHECK_FALSE(ReadFile(file, &byte, 1, &got, nullptr));
    CHECK(GetLastError() == ERROR_GEN_FAILURE);
    CloseHandle(file);
}

TEST_CASE("threads that share a file all read on after suspends") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open(L"T:\\data", GENERIC_READ, OPEN_EXISTING, FILE_FLAG_OVERLAPPED);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    std::atomic<int> wrong{0}, running{3};
    std::vector<std::thread> readers;
    for (unsigned from = 0; from < 3; ++from)
        readers.emplace_back([&, from] {
            for (int i = 0; i < 200; ++i) {
                char buffer[4] = {};
                OVERLAPPED at{};
                at.Offset = from;
                DWORD got = 0;
                if (!ReadFile(file, buffer, 4, &got, &at) && GetLastError() == ERROR_IO_PENDING)
                    GetOverlappedResult(file, &at, &got, TRUE);
                if (got != 4 || std::string(buffer, 4) != std::string("0123456789").substr(from, 4)) ++wrong;
            }
            --running;
        });
    for (int i = 0; i < 20 && running; ++i) {
        jet2::os::lose_open_files();
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    for (std::thread& reader : readers) reader.join();
    CHECK(wrong == 0);
    CloseHandle(file);
}

TEST_CASE("the log goes on after a suspend") {
    TempTree tree;
    jet2::log_open(tree.path("log").c_str());
    jet2::log_line("before");
    jet2::log_flush();
    jet2::os::lose_open_files();
    jet2::log_line("after");
    jet2::log_close();
    const std::string text = tree.read("log");
    CHECK(text.find("before") != std::string::npos);
    CHECK(text.find("after") != std::string::npos);
}
