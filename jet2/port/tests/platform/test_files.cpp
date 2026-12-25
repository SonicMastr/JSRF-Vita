// Paths (drive letters, case), files, directories and find-first.
#include <windows.h>

#include <sys/stat.h>

#include <set>
#include <string>
#include <vector>

#include "doctest.h"
#include "pc/os_std.h"
#include "temp_tree.h"

using test_support::TempTree;
using test_support::widen;

namespace {

HANDLE open(const wchar_t* path, DWORD access = GENERIC_READ, DWORD disposition = OPEN_EXISTING, DWORD flags = 0) {
    return CreateFileW(path, access, FILE_SHARE_READ, nullptr, disposition, flags, nullptr);
}

std::string read_all(HANDLE file) {
    std::string text;
    char buffer[7];
    DWORD got = 0;
    while (ReadFile(file, buffer, sizeof buffer, &got, nullptr) && got) text.append(buffer, got);
    return text;
}

std::set<std::wstring> find_names(const wchar_t* pattern) {
    std::set<std::wstring> names;
    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(pattern, &data);
    if (find == INVALID_HANDLE_VALUE) return names;
    do names.insert(data.cFileName);
    while (FindNextFileW(find, &data));
    CHECK(GetLastError() == ERROR_NO_MORE_FILES);
    FindClose(find);
    return names;
}

}  // namespace

TEST_CASE("Xbox drive letters map to the configured folders") {
    TempTree tree;
    CHECK(HostNativePath(L"D:\\Media\\a.bin") == tree.path("game/Media/a.bin"));
    CHECK(HostNativePath(L"d:/Media") == tree.path("game/Media"));
    CHECK(HostNativePath(L"T:\\x") == tree.path("save/x"));
    CHECK(HostNativePath(L"U:\\x") == tree.path("save/x"));
    CHECK(HostNativePath(L"Z:\\") == tree.path("cache"));
    CHECK(HostNativePath(L"D:") == tree.path("game"));
}

TEST_CASE("device paths pass through, relative ones are under the base folder, and dots are removed") {
    TempTree tree;
    CHECK(HostNativePath(L"ux0:\\data\\jsrf\\game\\a") == "ux0:data/jsrf/game/a");
    CHECK(HostNativePath(L"ux0:data/jsrf/") == "ux0:data/jsrf");
    CHECK(HostNativePath(L"host0:C:\\Users\\x\\data\\f") == "host0:C:/Users/x/data/f");
    CHECK(HostNativePath(L"app0:sce_sys") == "app0:sce_sys");
    CHECK(HostNativePath(L"logs\\a.txt") == tree.path("logs/a.txt"));
    CHECK(HostNativePath(L"D:\\a\\.\\b\\..\\c") == tree.path("game/a/c"));
    CHECK(HostNativePath(L"D:\\..\\..\\x") == tree.path("game/x"));
}

// A folder of the game's holds up to 622 files, and the memory card's file system goes through a folder for each name:
// listing one, or asking for a name again, cost the game 35 ms a file while it played (2026-12-24). Its names are the
// same whatever their case (1st_read guide, app0: "UTF-8, case-insensitive"), so nothing needs to be looked for.
TEST_CASE("a file is opened by its name as it is written, without a question about it first") {
    TempTree tree;
    tree.make("game/Media");
    tree.write("game/Media/Beat.dat", "beat");
    jet2::os::count_path_questions();
    HANDLE file = open(L"D:\\Media\\Beat.dat");
    REQUIRE(file != INVALID_HANDLE_VALUE);
    CHECK(jet2::os::count_path_questions() == 0);
    CHECK(read_all(file) == "beat");
    CloseHandle(file);
    CHECK(HostNativePath(L"D:\\MEDIA\\beat.DAT") == tree.path("game/MEDIA/beat.DAT"));
}

TEST_CASE("a file that is not there costs one question, about its folder") {
    TempTree tree;
    tree.make("game/Media");
    jet2::os::count_path_questions();
    CHECK(open(L"D:\\Media\\none.dat") == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(jet2::os::count_path_questions() == 1);
}

TEST_CASE("creation dispositions and their errors") {
    TempTree tree;
    CHECK(open(L"T:\\none") == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(open(L"T:\\no\\where") == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_PATH_NOT_FOUND);

    HANDLE file = open(L"T:\\new", GENERIC_WRITE, CREATE_NEW);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    DWORD written = 0;
    CHECK(WriteFile(file, "hello", 5, &written, nullptr) == TRUE);
    CHECK(written == 5);
    CloseHandle(file);
    CHECK(open(L"T:\\new", GENERIC_WRITE, CREATE_NEW) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_EXISTS);

    file = open(L"T:\\new", GENERIC_WRITE, OPEN_ALWAYS);
    CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    CloseHandle(file);
    CHECK(tree.read("save/new") == "hello");

    file = open(L"T:\\new", GENERIC_WRITE, CREATE_ALWAYS);
    CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    CloseHandle(file);
    CHECK(tree.read("save/new").empty());

    file = open(L"T:\\other", GENERIC_WRITE, OPEN_ALWAYS);
    CHECK(GetLastError() == ERROR_SUCCESS);
    CloseHandle(file);

    tree.make("save/dir");
    CHECK(open(L"T:\\dir") == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_ACCESS_DENIED);
}

TEST_CASE("reading and writing move the file pointer, and end of file reads nothing") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open(L"T:\\data", GENERIC_READ | GENERIC_WRITE);
    REQUIRE(file != INVALID_HANDLE_VALUE);
    char buffer[4];
    DWORD got = 0;
    CHECK(ReadFile(file, buffer, 4, &got, nullptr) == TRUE);
    CHECK(std::string(buffer, got) == "0123");
    CHECK(SetFilePointer(file, 2, nullptr, FILE_CURRENT) == 6);
    CHECK(ReadFile(file, buffer, 4, &got, nullptr) == TRUE);
    CHECK(std::string(buffer, got) == "6789");
    CHECK(ReadFile(file, buffer, 4, &got, nullptr) == TRUE);
    CHECK(got == 0);
    CHECK(SetFilePointer(file, -3, nullptr, FILE_END) == 7);
    LARGE_INTEGER distance, position;
    distance.QuadPart = -100;
    CHECK(SetFilePointerEx(file, distance, &position, FILE_BEGIN) == FALSE);
    distance.QuadPart = 1;
    CHECK(SetFilePointerEx(file, distance, &position, FILE_CURRENT) == TRUE);
    CHECK(position.QuadPart == 8);
    CHECK(WriteFile(file, "AB", 2, &got, nullptr) == TRUE);
    CHECK(SetFilePointer(file, 4, nullptr, FILE_BEGIN) == 4);
    CHECK(FlushFileBuffers(file) == TRUE);
    DWORD high = 7;
    CHECK(GetFileSize(file, &high) == 10);
    CHECK(high == 0);
    LARGE_INTEGER size;
    CHECK(GetFileSizeEx(file, &size) == TRUE);
    CHECK(size.QuadPart == 10);
    CloseHandle(file);
    CHECK(tree.read("save/data") == "01234567AB");
    CHECK(GetFileSize(file, nullptr) == INVALID_FILE_SIZE);
}

TEST_CASE("an OVERLAPPED on an ordinary handle reads at its offset and completes at once") {
    TempTree tree;
    tree.write("save/data", "0123456789");
    HANDLE file = open(L"T:\\data");
    char buffer[4];
    DWORD got = 0;
    OVERLAPPED at{};
    at.Offset = 3;
    CHECK(ReadFile(file, buffer, 4, &got, &at) == TRUE);
    CHECK(std::string(buffer, got) == "3456");
    CHECK(at.InternalHigh == 4);
    CHECK(HasOverlappedIoCompleted(&at));
    at.Offset = 10;
    CHECK(ReadFile(file, buffer, 4, &got, &at) == FALSE);
    CHECK(GetLastError() == ERROR_HANDLE_EOF);
    CloseHandle(file);
}

TEST_CASE("directories: create, remove and their errors") {
    TempTree tree;
    CHECK(CreateDirectoryW(L"T:\\a", nullptr) == TRUE);
    CHECK(CreateDirectoryW(L"T:\\a\\", nullptr) == FALSE);
    CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(CreateDirectoryW(L"T:\\x\\y", nullptr) == FALSE);
    CHECK(GetLastError() == ERROR_PATH_NOT_FOUND);
    tree.write("save/a/f", "1");
    CHECK(RemoveDirectoryW(L"T:\\a") == FALSE);
    CHECK(GetLastError() == ERROR_DIR_NOT_EMPTY);
    CHECK(DeleteFileW(L"T:\\a") == FALSE);
    CHECK(GetLastError() == ERROR_ACCESS_DENIED);
    CHECK(DeleteFileW(L"T:\\a\\f") == TRUE);
    CHECK(DeleteFileW(L"T:\\a\\f") == FALSE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(RemoveDirectoryW(L"T:\\a") == TRUE);
    CHECK(GetFileAttributesW(L"T:\\a") == INVALID_FILE_ATTRIBUTES);
}

TEST_CASE("move and copy") {
    TempTree tree;
    tree.write("save/one", "1");
    tree.write("save/two", "2");
    CHECK(MoveFileExW(L"T:\\one", L"T:\\two", 0) == FALSE);
    CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(MoveFileExW(L"T:\\one", L"T:\\two", MOVEFILE_REPLACE_EXISTING) == TRUE);
    CHECK(tree.read("save/two") == "1");
    CHECK(CopyFileW(L"T:\\two", L"T:\\three", TRUE) == TRUE);
    CHECK(CopyFileW(L"T:\\two", L"T:\\three", TRUE) == FALSE);
    CHECK(GetLastError() == ERROR_FILE_EXISTS);
    CHECK(tree.read("save/three") == "1");
    CHECK(CopyFileW(L"T:\\none", L"T:\\four", TRUE) == FALSE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(MoveFileExW(L"T:\\none", L"T:\\four", 0) == FALSE);
    CHECK(SetFileAttributesW(L"T:\\two", FILE_ATTRIBUTE_NORMAL) == TRUE);
    CHECK(SetFileAttributesW(L"T:\\none", FILE_ATTRIBUTE_NORMAL) == FALSE);
}

TEST_CASE("find lists what matches, without dot entries") {
    TempTree tree;
    tree.make("save/g");
    tree.make("save/g/Sub");
    tree.write("save/g/a.xbx", "12345");
    tree.write("save/g/B.XBX", "");
    tree.write("save/g/c.txt", "");
    CHECK(find_names(L"U:\\g\\*") == std::set<std::wstring>{L"a.xbx", L"B.XBX", L"c.txt", L"Sub"});
    CHECK(find_names(L"U:\\g\\*.*") == std::set<std::wstring>{L"a.xbx", L"B.XBX", L"c.txt", L"Sub"});
    CHECK(find_names(L"U:\\g\\*.xbx") == std::set<std::wstring>{L"a.xbx", L"B.XBX"});
    CHECK(find_names(L"U:\\g\\?.TXT") == std::set<std::wstring>{L"c.txt"});
    CHECK(find_names(L"U:\\g\\a.xbx") == std::set<std::wstring>{L"a.xbx"});

    WIN32_FIND_DATAW data;
    HANDLE find = FindFirstFileW(L"U:\\g\\a.xbx", &data);
    REQUIRE(find != INVALID_HANDLE_VALUE);
    CHECK(data.nFileSizeLow == 5);
    CHECK(data.dwFileAttributes == FILE_ATTRIBUTE_ARCHIVE);
    CHECK((data.ftLastWriteTime.dwHighDateTime > 0));
    CHECK(FindNextFileW(find, &data) == FALSE);
    CHECK(FindClose(find) == TRUE);

    CHECK(FindFirstFileW(L"U:\\g\\*.none", &data) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(FindFirstFileW(L"U:\\nothing\\*", &data) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_PATH_NOT_FOUND);
}

// CRI asks for the size of each sound it opens this way, while the game waits (Jet2 src/CRI/wxci.c, wxci_filesize_lower).
TEST_CASE("find looks a name without wildcards up and does not read its folder") {
    TempTree tree;
    tree.make("save/g");
    tree.write("save/g/voice.adx", "12345");
    const std::string folder = tree.path("save/g");
    REQUIRE(chmod(folder.c_str(), 0311) == 0);   // its files can be reached, but it cannot be listed
    WIN32_FIND_DATAW data;
    const HANDLE find = FindFirstFileW(L"U:\\g\\voice.adx", &data);
    const HANDLE none = FindFirstFileW(L"U:\\g\\none.adx", &data);
    const DWORD none_error = GetLastError();
    chmod(folder.c_str(), 0755);
    REQUIRE(find != INVALID_HANDLE_VALUE);
    CHECK(none == INVALID_HANDLE_VALUE);
    CHECK(none_error == ERROR_FILE_NOT_FOUND);

    const HANDLE again = FindFirstFileW(L"U:\\g\\voice.adx", &data);
    CHECK(std::wstring(data.cFileName) == L"voice.adx");
    CHECK(data.nFileSizeLow == 5);
    CHECK(FindNextFileW(again, &data) == FALSE);
    CHECK(FindFirstFileW(L"U:\\nothing\\voice.adx", &data) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_PATH_NOT_FOUND);
    FindClose(find);
    FindClose(again);
}

TEST_CASE("file attributes with size and times") {
    TempTree tree;
    tree.write("save/f", "abc");
    WIN32_FILE_ATTRIBUTE_DATA data{};
    CHECK(GetFileAttributesExW(L"T:\\f", GetFileExInfoStandard, &data) == TRUE);
    CHECK(data.nFileSizeLow == 3);
    // Written now: after 2024-01-01 00:00:00 UTC as a FILETIME.
    CHECK(((ULONGLONG)data.ftLastWriteTime.dwHighDateTime << 32 | data.ftLastWriteTime.dwLowDateTime) >=
          133485408000000000ull);
    CHECK(GetFileAttributesExW(L"T:\\g", GetFileExInfoStandard, &data) == FALSE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
}

TEST_CASE("_wfopen takes the game's paths") {
    TempTree tree;
    FILE* file = _wfopen(L"T:\\text", L"wb");
    REQUIRE(file != nullptr);
    fputs("ok", file);
    fclose(file);
    CHECK(tree.read("save/text") == "ok");
    CHECK(_wfopen(L"T:\\none", L"rb") == nullptr);
}

// The Vita has 2048 locks, semaphores and the like for a program, and the game opens a file for each voice line and
// each piece of a stage.
TEST_CASE("a closed file leaves no lock behind") {
    TempTree tree;
    tree.write("save/data", "0123");
    CloseHandle(open(L"T:\\data"));  // (what the first use of the layer makes for good)
    const int before = jet2::os::live_mutexes();
    for (int i = 0; i < 20; ++i) {
        HANDLE file = open(L"T:\\data");
        REQUIRE(file != INVALID_HANDLE_VALUE);
        CHECK(read_all(file) == "0123");
        CloseHandle(file);
    }
    CHECK(jet2::os::live_mutexes() == before);
}

// Jet2 makes mods\graffiti by itself in the first single-player game. Listing the disc for it took 40 seconds of every
// later start on the console.
TEST_CASE("the folders Jet2 keeps in mods are not mods") {
    TempTree tree;
    const wchar_t* const mods = L"T:\\mods\\";
    CHECK_FALSE(jet2::has_mods(mods));  // no folder at all
    tree.make("save/mods");
    CHECK_FALSE(jet2::has_mods(mods));
    tree.make("save/mods/graffiti");
    tree.write("save/mods/graffiti/tag.dat", "x");
    tree.make("save/mods/Music");
    tree.make("save/mods/skins");
    tree.make("save/mods/__MACOSX");
    tree.write("save/mods/.DS_Store", "x");
    CHECK_FALSE(jet2::has_mods(mods));

    SUBCASE("a loose file is one") { tree.write("save/mods/beat.dat", "x"); }
    SUBCASE("a folder is one") { tree.make("save/mods/graffiti pack"); }
    CHECK(jet2::has_mods(mods));
}
