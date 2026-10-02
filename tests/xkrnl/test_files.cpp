#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "io_constants.h"
#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;
namespace fs = std::filesystem;

namespace {

// The links XapiInitProcess makes for D:, plus an E: for the hard disk's partition 1.
void link_drives() {
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0"), e("\\??\\E:"), hdd("\\Device\\Harddisk0\\Partition1");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    REQUIRE(IoCreateSymbolicLink(e.get(), hdd.get()) == STATUS_SUCCESS);
}

void write_host_file(const fs::path& p, const std::string& text) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << text;
}

std::mutex g_log_lock;
std::vector<std::string> g_log;
void capture_log(LogLevel, const char* line) {
    std::lock_guard<std::mutex> guard(g_log_lock);
    g_log.push_back(line);
}

int g_apc_calls = 0;
void XBOXAPI count_apc(PVOID, IO_STATUS_BLOCK*, ULONG) {
    ++g_apc_calls;
}

}  // namespace

TEST_CASE("the disc reads like a disc: offsets, the file position, end of file, and no writes (spec M2 §4.5)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "Media" / "Test.bin", "0123456789");
    XPath p("\\??\\D:\\media\\test.BIN");   // FATX is case-insensitive
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ | SYNCHRONIZE, p.get(), &iosb, FILE_SHARE_READ,
                       FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OPENED);
    char buf[8] = {};
    LARGE_INTEGER at{2};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &at) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "2345");
    // No offset: carry on from the file position, which the last read left at 6.
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 8, nullptr) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "6789");
    CHECK(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 8, nullptr) == STATUS_END_OF_FILE);
    CHECK(iosb.Information == 0);
    CHECK(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, buf, 1, nullptr) == STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(NtClose(h) == STATUS_SUCCESS);

    CHECK(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN, 0) == STATUS_MEDIA_WRITE_PROTECTED);
    XPath fresh("\\??\\D:\\new.bin");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, fresh.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_MEDIA_WRITE_PROTECTED);
    XPath missing("\\??\\D:\\nothere.bin");
    CHECK(NtOpenFile(&h, GENERIC_READ, missing.get(), &iosb, 0, 0) == STATUS_OBJECT_NAME_NOT_FOUND);
    XPath missing_dir("\\??\\D:\\nodir\\x.bin");
    CHECK(NtOpenFile(&h, GENERIC_READ, missing_dir.get(), &iosb, 0, 0) == STATUS_OBJECT_PATH_NOT_FOUND);
}

TEST_CASE("files on the hard disk: create, write, query, resize, rename and delete") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\save.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, nullptr, FILE_ATTRIBUTE_NORMAL, 0,
                         FILE_CREATE, FILE_SYNCHRONOUS_IO_NONALERT) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));   // partition 1 is <userdata>/hdd
    LARGE_INTEGER zero{0};
    REQUIRE(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("hello"), 5, &zero) == STATUS_SUCCESS);
    CHECK(iosb.Information == 5);

    FILE_STANDARD_INFORMATION standard{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 5);
    CHECK(standard.AllocationSize.QuadPart == 16384);   // one 16 KB FATX cluster
    CHECK(standard.Directory == 0);
    FILE_POSITION_INFORMATION position{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &position, sizeof position, FilePositionInformation) == STATUS_SUCCESS);
    CHECK(position.CurrentByteOffset.QuadPart == 5);
    FILE_NETWORK_OPEN_INFORMATION open_info{};
    REQUIRE(NtQueryInformationFile(h, &iosb, &open_info, sizeof open_info, FileNetworkOpenInformation) ==
            STATUS_SUCCESS);
    CHECK(open_info.EndOfFile.QuadPart == 5);
    CHECK(open_info.FileAttributes == FILE_ATTRIBUTE_NORMAL);
    CHECK(open_info.LastWriteTime.QuadPart > 0);
    CHECK(NtQueryInformationFile(h, &iosb, &standard, 4, FileStandardInformation) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, 9 /* FileNameInformation */) ==
          STATUS_NOT_IMPLEMENTED);

    FILE_END_OF_FILE_INFORMATION eof{{2}};
    REQUIRE(NtSetInformationFile(h, &iosb, &eof, sizeof eof, FileEndOfFileInformation) == STATUS_SUCCESS);
    REQUIRE(NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 2);

    XString new_name("\\??\\E:\\renamed.dat");
    FILE_RENAME_INFORMATION rename_info{FALSE, nullptr, *new_name.get()};
    REQUIRE(NtSetInformationFile(h, &iosb, &rename_info, sizeof rename_info, FileRenameInformation) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));
    char buf[4] = {};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);   // still usable
    CHECK(std::string(buf, iosb.Information) == "he");

    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    REQUIRE(NtSetInformationFile(h, &iosb, &disposition, sizeof disposition, FileDispositionInformation) ==
            STATUS_SUCCESS);
    REQUIRE(NtClose(h) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));   // deleted on close
}

TEST_CASE("create dispositions and directory options") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\a.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OPEN_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    LARGE_INTEGER zero{0};
    NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("xyz"), 3, &zero);
    NtClose(h);
    CHECK(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) == STATUS_OBJECT_NAME_COLLISION);
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_OVERWRITE_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OVERWRITTEN);
    FILE_STANDARD_INFORMATION standard{};
    NtQueryInformationFile(h, &iosb, &standard, sizeof standard, FileStandardInformation);
    CHECK(standard.EndOfFile.QuadPart == 0);
    NtClose(h);

    XPath dir("\\??\\E:\\folder");
    REQUIRE(NtCreateFile(&h, GENERIC_READ, dir.get(), &iosb, nullptr, 0, 0, FILE_CREATE, FILE_DIRECTORY_FILE) ==
            STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "hdd" / "folder"));
    NtClose(h);
    CHECK(NtOpenFile(&h, GENERIC_READ, dir.get(), &iosb, 0, FILE_NON_DIRECTORY_FILE) == STATUS_FILE_IS_A_DIRECTORY);
    CHECK(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_NOT_A_DIRECTORY);
}

TEST_CASE("synchronous I/O signals the event and queues the completion routine (M2-D4)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "x.bin", "abc");
    XPath p("\\??\\D:\\x.bin");
    HANDLE h = nullptr, event = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(&event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    char buf[3];
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    REQUIRE(NtReadFile(h, event, &count_apc, nullptr, &iosb, buf, 3, &zero) == STATUS_SUCCESS);   // never PENDING
    CHECK(NtWaitForSingleObject(event, FALSE, &zero) == STATUS_WAIT_0);
    CHECK(g_apc_calls == 0);   // runs in the next alertable wait, not before
    CHECK(NtWaitForSingleObjectEx(h, kUserMode, TRUE, &zero) == STATUS_WAIT_0);   // a file handle is always signaled
    LARGE_INTEGER one_second = relative_ms(1000);
    KEVENT never{};
    detail::init_dispatcher_header(never.Header, NotificationEvent, sizeof(KEVENT) / 4, 0);
    CHECK(KeWaitForSingleObject(&never, 0, kUserMode, TRUE, &one_second) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    NtClose(event);
    NtClose(h);
}

TEST_CASE("NtQueryVolumeInformationFile reports each device's size") {
    KernelFixture f;
    link_drives();
    XPath cache("\\Device\\Harddisk0\\Partition3");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, cache.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "cache" / "3"));   // made on first use
    FILE_FS_SIZE_INFORMATION size{};
    REQUIRE(NtQueryVolumeInformationFile(h, &iosb, &size, sizeof size, FileFsSizeInformation) == STATUS_SUCCESS);
    CHECK(size.BytesPerSector == 512);
    CHECK(size.SectorsPerAllocationUnit == 32);                 // 16 KB clusters
    CHECK(size.TotalAllocationUnits.QuadPart == 4096);          // 64 MB / 16 KB (spec M2 §4.5)
    CHECK(size.AvailableAllocationUnits.QuadPart == 4096);
    FILE_FS_FULL_SIZE_INFORMATION full{};
    REQUIRE(NtQueryVolumeInformationFile(h, &iosb, &full, sizeof full, FileFsFullSizeInformation) == STATUS_SUCCESS);
    CHECK(full.TotalAllocationUnits.QuadPart == 4096);
    CHECK(NtQueryVolumeInformationFile(h, &iosb, &size, sizeof size, 1 /* FileFsVolumeInformation */) ==
          STATUS_NOT_IMPLEMENTED);
    NtClose(h);
}

TEST_CASE("XAPI names files relative to the DOS devices directory, RootDirectory (HANDLE)-3 (0x001455A3)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "Media" / "a.bin", "data");
    // XAPI's CreateFile and FindFirstFile pass "D:\Media\a.bin" with this root, not "\??\D:\Media\a.bin".
    XString name("D:\\Media\\a.bin");
    OBJECT_ATTRIBUTES attributes{reinterpret_cast<HANDLE>(intptr_t(-3)), name.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, &attributes, &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    char buf[4] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    CHECK(std::string(buf, 4) == "data");
    NtClose(h);

    // Any other root that is not an open directory fails the call.
    OBJECT_ATTRIBUTES bad_root{reinterpret_cast<HANDLE>(intptr_t(0x1234)), name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(&h, GENERIC_READ, &bad_root, &iosb, FILE_SHARE_READ, 0) == STATUS_INVALID_HANDLE);
}

TEST_CASE("every open is logged with the Xbox path, the host path and the status; so is a file's first read") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    link_drives();
    write_host_file(f.root / "data" / "Media" / "a.bin", "data");
    XPath p("\\??\\D:\\Media\\a.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    char buf[4];
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    NtClose(h);
    std::lock_guard<std::mutex> guard(g_log_lock);
    int opens = 0, first_reads = 0;
    for (const std::string& line : g_log) {
        if (line.rfind("NtOpenFile \"\\??\\D:\\Media\\a.bin\" -> \"", 0) == 0 && line.find(": 0x00000000") != std::string::npos)
            ++opens;
        if (line.rfind("NtReadFile \"\\Device\\CdRom0\\Media\\a.bin\": first read of 4 bytes at offset 0", 0) == 0)
            ++first_reads;
    }
    CHECK(opens == 1);
    CHECK(first_reads == 1);   // only the first read is logged
}
