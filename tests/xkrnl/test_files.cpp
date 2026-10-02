#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>
#include <xplat/xplat.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#include "io_constants.h"
#include "io_file.h"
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
    XPath cache("\\Device\\Harddisk0\\Partition3\\");   // the trailing '\\' makes it the root directory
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

TEST_CASE("FILE_OPEN_FOR_FREE_SPACE_QUERY is accepted: GetDiskFreeSpaceEx's open (0x001464AD, 0x0014A900, 0x001468ED)") {
    KernelFixture f;
    link_drives();
    // XAPI opens "D:\\" with RootDirectory (HANDLE)-3, access 0x100001, share 3, options 0x800021 (DIRECTORY_FILE |
    // SYNCHRONOUS_IO_NONALERT | FILE_OPEN_FOR_FREE_SPACE_QUERY), then asks for FileFsSizeInformation (0x0014646E).
    XString name("D:\\");
    OBJECT_ATTRIBUTES attributes{dos_devices_directory(), name.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, SYNCHRONIZE | FILE_READ_DATA, &attributes, &iosb, FILE_SHARE_READ | FILE_SHARE_WRITE,
                       0x00800021) == STATUS_SUCCESS);
    FILE_FS_SIZE_INFORMATION size{};
    REQUIRE(NtQueryVolumeInformationFile(h, &iosb, &size, sizeof size, FileFsSizeInformation) == STATUS_SUCCESS);
    CHECK(size.TotalAllocationUnits.QuadPart > 0);
    NtClose(h);
}

TEST_CASE("a RootDirectory handle that is not a file is refused with a type mismatch") {
    KernelFixture f;
    link_drives();
    HANDLE event = nullptr, h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateEvent(&event, nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    XString name("x");
    OBJECT_ATTRIBUTES under_event{event, name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(&h, GENERIC_READ, &under_event, &iosb, 0, 0) == STATUS_OBJECT_TYPE_MISMATCH);
    NtClose(event);
}

TEST_CASE("a refused open still logs the Xbox path that was asked for") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    link_drives();
    XPath p("\\??\\D:\\o.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, 0x100) == STATUS_NOT_IMPLEMENTED);
    std::lock_guard<std::mutex> guard(g_log_lock);
    int lines = 0;
    for (const std::string& line : g_log)
        lines += line.rfind("NtOpenFile \"\\??\\D:\\o.bin\" -> \"", 0) == 0 && line.find(": 0xC0000002") != std::string::npos;
    CHECK(lines == 1);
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

TEST_CASE("a zero-length read does not use up the first-read log line") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    link_drives();
    write_host_file(f.root / "data" / "b.bin", "data");
    XPath p("\\??\\D:\\b.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    char buf[4];
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 0, &zero) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0);
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);
    NtClose(h);
    std::lock_guard<std::mutex> guard(g_log_lock);
    int first_reads = 0;
    for (const std::string& line : g_log)
        if (line.rfind("NtReadFile \"\\Device\\CdRom0\\b.bin\": first read of 4 bytes at offset 0", 0) == 0) ++first_reads;
    CHECK(first_reads == 1);
}

TEST_CASE("FILE_DELETE_ON_CLOSE deletes only after a successful open, and never on the disc") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "keep.bin", "disc");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    XPath disc("\\??\\D:\\keep.bin");
    CHECK(NtOpenFile(&h, GENERIC_READ, disc.get(), &iosb, 0, FILE_DELETE_ON_CLOSE) == STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(NtCreateFile(&h, GENERIC_READ | DELETE, disc.get(), &iosb, nullptr, 0, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE) ==
          STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(fs::exists(f.root / "data" / "keep.bin"));

    // A COLLISION open with the flag must not delete the file that is already there.
    write_host_file(f.root / "userdata" / "hdd" / "mine.dat", "x");
    XPath mine("\\??\\E:\\mine.dat");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, mine.get(), &iosb, nullptr, 0, 0, FILE_CREATE, FILE_DELETE_ON_CLOSE) ==
          STATUS_OBJECT_NAME_COLLISION);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "mine.dat"));

    // A successful open with the flag does delete on close.
    XPath temp("\\??\\E:\\temp.dat");
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE | DELETE, temp.get(), &iosb, nullptr, 0, 0, FILE_CREATE,
                         FILE_DELETE_ON_CLOSE) == STATUS_SUCCESS);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "temp.dat"));
    NtClose(h);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "temp.dat"));
}

TEST_CASE("a path cannot leave the device's host folder, whatever the host's separators") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "secret.txt", "outside");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    XPath slash("\\??\\D:\\Media/../../secret.txt");
    CHECK(NtOpenFile(&h, GENERIC_READ, slash.get(), &iosb, 0, 0) == STATUS_OBJECT_NAME_INVALID);
    XPath hdd("\\??\\E:\\../../secret.txt");
    CHECK(NtOpenFile(&h, GENERIC_READ, hdd.get(), &iosb, 0, 0) == STATUS_OBJECT_NAME_INVALID);
    XPath stream("\\??\\E:\\save.dat:hidden");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, stream.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_OBJECT_NAME_INVALID);
    XPath device_name("\\??\\E:\\nul");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, device_name.get(), &iosb, nullptr, 0, 0, FILE_OPEN_IF, 0) ==
          STATUS_OBJECT_NAME_INVALID);
    // The same through RootDirectory = the DOS devices directory (what XAPI passes).
    XString dos_name("E:\\a/../../secret.txt");
    OBJECT_ATTRIBUTES attributes{dos_devices_directory(), dos_name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(&h, GENERIC_READ, &attributes, &iosb, 0, 0) == STATUS_OBJECT_NAME_INVALID);
}

TEST_CASE("a DELETE-only open shares the file with other readers; a data-write open does not need to") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "old.dat", "x");
    XPath p("\\??\\E:\\old.dat");
    HANDLE reader = nullptr, deleter = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&reader, GENERIC_READ, p.get(), &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    // XAPI's DeleteFile (0x00145D84) opens with access DELETE only (0x10000, share 7).
    REQUIRE(NtOpenFile(&deleter, DELETE, p.get(), &iosb, 7, 0) == STATUS_SUCCESS);
    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    REQUIRE(NtSetInformationFile(deleter, &iosb, &disposition, sizeof disposition, FileDispositionInformation) ==
            STATUS_SUCCESS);
    NtClose(reader);
    NtClose(deleter);   // the last close removes the file
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "old.dat"));
}

TEST_CASE("two read opens of one file work at the same time") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "twice.bin", "abcd");
    XPath p("\\??\\D:\\twice.bin");
    HANDLE a = nullptr, b = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&a, GENERIC_READ, p.get(), &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(&b, GENERIC_READ, p.get(), &iosb, FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    char buf[4] = {};
    LARGE_INTEGER two{2};
    REQUIRE(NtReadFile(a, nullptr, nullptr, nullptr, &iosb, buf, 2, &two) == STATUS_SUCCESS);
    CHECK(std::string(buf, 2) == "cd");
    REQUIRE(NtReadFile(b, nullptr, nullptr, nullptr, &iosb, buf, 2, nullptr) == STATUS_SUCCESS);   // b has its own position
    CHECK(std::string(buf, 2) == "ab");
    NtClose(a);
    NtClose(b);
}

TEST_CASE("unknown CreateOptions bits are refused with a warning (M2-D7)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "o.bin", "x");
    XPath p("\\??\\D:\\o.bin");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, 0x100) == STATUS_NOT_IMPLEMENTED);
    CHECK(h == nullptr);
    // The bits XAPI derives from the Win32 flags are all accepted (0x001455A3, 0x00145E7E, 0x0014A8D0).
    const ULONG known = FILE_WRITE_THROUGH | FILE_SEQUENTIAL_ONLY | FILE_NO_INTERMEDIATE_BUFFERING |
                        FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT | FILE_RANDOM_ACCESS |
                        FILE_OPEN_FOR_BACKUP_INTENT;
    REQUIRE(NtOpenFile(&h, GENERIC_READ, p.get(), &iosb, 0, known) == STATUS_SUCCESS);
    NtClose(h);
}

TEST_CASE("ByteOffset: -2 is the file position, -1 appends to a write, other negative values are invalid") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\offsets.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER zero{0}, end{-1}, bad{-5}, position{-2};
    REQUIRE(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("abc"), 3, &zero) == STATUS_SUCCESS);
    REQUIRE(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("def"), 3, &end) == STATUS_SUCCESS);
    REQUIRE(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("ghi"), 3, &position) == STATUS_SUCCESS);
    CHECK(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, const_cast<char*>("x"), 1, &bad) == STATUS_INVALID_PARAMETER);
    char buf[16] = {};
    CHECK(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 1, &end) == STATUS_INVALID_PARAMETER);   // not for reads
    CHECK(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 1, &bad) == STATUS_INVALID_PARAMETER);
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 9, &zero) == STATUS_SUCCESS);
    CHECK(std::string(buf, iosb.Information) == "abcdefghi");
    NtClose(h);
}

TEST_CASE("FILE_SUPERSEDE empties a file, FILE_OVERWRITE needs one to exist") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "s.dat", "xyz");
    XPath p("\\??\\E:\\s.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_SUPERSEDE, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_SUPERSEDED);
    NtClose(h);
    CHECK(fs::file_size(f.root / "userdata" / "hdd" / "s.dat") == 0);
    XPath missing("\\??\\E:\\none.dat");
    CHECK(NtCreateFile(&h, GENERIC_WRITE, missing.get(), &iosb, nullptr, 0, 0, FILE_OVERWRITE, 0) ==
          STATUS_OBJECT_NAME_NOT_FOUND);
    REQUIRE(NtCreateFile(&h, GENERIC_WRITE, missing.get(), &iosb, nullptr, 0, 0, FILE_SUPERSEDE, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);   // nothing to supersede
    NtClose(h);
}

TEST_CASE("NtFlushBuffersFile succeeds on files and directories and rejects a closed handle") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\flush.dat"), dir("\\??\\E:\\");
    HANDLE file = nullptr, directory = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&file, GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(&directory, GENERIC_READ, dir.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtFlushBuffersFile(file, &iosb) == STATUS_SUCCESS);
    CHECK(NtFlushBuffersFile(directory, &iosb) == STATUS_SUCCESS);
    NtClose(file);
    CHECK(NtFlushBuffersFile(file, &iosb) == STATUS_INVALID_HANDLE);
    NtClose(directory);
}

TEST_CASE("renaming onto an existing file needs ReplaceIfExists") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "from.dat", "from");
    write_host_file(f.root / "userdata" / "hdd" / "to.dat", "to");
    XPath p("\\??\\E:\\from.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    XString target("\\??\\E:\\to.dat");
    FILE_RENAME_INFORMATION keep{FALSE, nullptr, *target.get()};
    CHECK(NtSetInformationFile(h, &iosb, &keep, sizeof keep, FileRenameInformation) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "from.dat"));
    char buf[4] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 4, &zero) == STATUS_SUCCESS);   // still open and usable
    CHECK(std::string(buf, iosb.Information) == "from");
    FILE_RENAME_INFORMATION replace{TRUE, nullptr, *target.get()};
    REQUIRE(NtSetInformationFile(h, &iosb, &replace, sizeof replace, FileRenameInformation) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "from.dat"));
    NtClose(h);   // the open handle shares nothing on Windows, so read the file only after it is closed
    std::ifstream in(f.root / "userdata" / "hdd" / "to.dat", std::ios::binary);
    std::string content((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    CHECK(content == "from");
}

TEST_CASE("RootDirectory may be an open directory; a file or an unknown handle is refused") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "folder" / "inside.txt", "in");
    XPath dir("\\??\\E:\\folder");
    HANDLE directory = nullptr, h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&directory, GENERIC_READ, dir.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    XString name("inside.txt");
    OBJECT_ATTRIBUTES relative{directory, name.get(), OBJ_CASE_INSENSITIVE};
    REQUIRE(NtOpenFile(&h, GENERIC_READ, &relative, &iosb, 0, 0) == STATUS_SUCCESS);
    char buf[2] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 2, &zero) == STATUS_SUCCESS);
    CHECK(std::string(buf, 2) == "in");
    // A file is not a directory.
    HANDLE file_root = h;
    XString other("x");
    OBJECT_ATTRIBUTES under_file{file_root, other.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h2 = nullptr;
    CHECK(NtOpenFile(&h2, GENERIC_READ, &under_file, &iosb, 0, 0) == STATUS_NOT_A_DIRECTORY);
    NtClose(h);
    NtClose(directory);
    OBJECT_ATTRIBUTES closed{directory, other.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(&h2, GENERIC_READ, &closed, &iosb, 0, 0) == STATUS_INVALID_HANDLE);
}

TEST_CASE("a file whose host handle is gone (a failed rename reopen) fails reads and writes instead of crashing") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\gone.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    {
        detail::FileRef ref(detail::state(), h);
        REQUIRE(ref);
        xplat_file_close(ref->file);
        ref->file = nullptr;
    }
    char buf[2] = {};
    LARGE_INTEGER zero{0};
    CHECK(NtReadFile(h, nullptr, nullptr, nullptr, &iosb, buf, 2, &zero) == STATUS_FILE_CLOSED);
    CHECK(NtWriteFile(h, nullptr, nullptr, nullptr, &iosb, buf, 2, &zero) == STATUS_FILE_CLOSED);
    NtClose(h);
}

TEST_CASE("deleting a directory that is not empty is refused when the disposition is set") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "full" / "x.dat", "x");
    fs::create_directories(f.root / "userdata" / "hdd" / "empty");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    XPath full("\\??\\E:\\full"), empty("\\??\\E:\\empty");
    REQUIRE(NtOpenFile(&h, DELETE, full.get(), &iosb, 7, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtSetInformationFile(h, &iosb, &disposition, sizeof disposition, FileDispositionInformation) ==
          STATUS_DIRECTORY_NOT_EMPTY);
    NtClose(h);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "full" / "x.dat"));
    REQUIRE(NtOpenFile(&h, DELETE, empty.get(), &iosb, 7, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtSetInformationFile(h, &iosb, &disposition, sizeof disposition, FileDispositionInformation) ==
          STATUS_SUCCESS);
    NtClose(h);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "empty"));
}

TEST_CASE("handles still open when the kernel is destroyed are closed, so the host files are released") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\open.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    f.kernel.reset();   // a leaked host handle would keep the file locked on Windows
    std::error_code ec;
    fs::remove(f.root / "userdata" / "hdd" / "open.dat", ec);
    CHECK_FALSE(ec);
}

TEST_CASE("renaming onto a device or a drive root is refused, and the file stays (final M2 review, Minor 5)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "keep.dat", "keep");
    XPath p("\\??\\E:\\keep.dat");
    HANDLE h = nullptr;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(&h, GENERIC_READ | GENERIC_WRITE, p.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    // ReplaceIfExists is set: an unchecked target would be handed to the host's rename as the partition's folder.
    for (const char* target : {"\\Device\\Harddisk0\\Partition1", "\\Device\\Harddisk0\\Partition1\\", "\\??\\E:\\"}) {
        XString name(target);
        FILE_RENAME_INFORMATION rename_info{TRUE, nullptr, *name.get()};
        INFO("target ", target);
        CHECK(NtSetInformationFile(h, &iosb, &rename_info, sizeof rename_info, FileRenameInformation) ==
              STATUS_INVALID_PARAMETER);
    }
    NtClose(h);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "keep.dat"));
}

// Status block rule (io_file.h, complete_io): once the handle is valid, a failure is also written to the status block.
TEST_CASE("a read, write or directory query that is refused still fills the status block (final M2 review, Minor 9)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "folder" / "inside.txt", "in");
    HANDLE directory = nullptr, file = nullptr;
    IO_STATUS_BLOCK iosb{};
    XPath dir_path("\\??\\E:\\folder"), file_path("\\??\\E:\\folder\\inside.txt");
    REQUIRE(NtOpenFile(&directory, GENERIC_READ, dir_path.get(), &iosb, 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(&file, GENERIC_READ, file_path.get(), &iosb, 0, 0) == STATUS_SUCCESS);
    char buffer[64] = {};
    LARGE_INTEGER zero{0};
    const NTSTATUS untouched = 0x7EADBEEF;

    iosb.Status = untouched;
    CHECK(NtReadFile(directory, nullptr, nullptr, nullptr, &iosb, buffer, 4, &zero) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(iosb.Status == STATUS_INVALID_DEVICE_REQUEST);
    iosb.Status = untouched;
    CHECK(NtWriteFile(directory, nullptr, nullptr, nullptr, &iosb, buffer, 4, &zero) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(iosb.Status == STATUS_INVALID_DEVICE_REQUEST);
    iosb.Status = untouched;
    CHECK(NtQueryDirectoryFile(file, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, FileDirectoryInformation,
                               nullptr, TRUE) == STATUS_INVALID_PARAMETER);
    CHECK(iosb.Status == STATUS_INVALID_PARAMETER);
    iosb.Status = untouched;
    CHECK(NtQueryDirectoryFile(directory, nullptr, nullptr, nullptr, &iosb, buffer, sizeof buffer, 0x7777, nullptr,
                               TRUE) == STATUS_NOT_IMPLEMENTED);
    CHECK(iosb.Status == STATUS_NOT_IMPLEMENTED);
    // A handle that is not open never reaches a file system: nothing is written.
    iosb.Status = untouched;
    CHECK(NtReadFile(reinterpret_cast<HANDLE>(uintptr_t(0x7777)), nullptr, nullptr, nullptr, &iosb, buffer, 4, &zero) ==
          STATUS_INVALID_HANDLE);
    CHECK(iosb.Status == untouched);
    NtClose(file);
    NtClose(directory);
}
