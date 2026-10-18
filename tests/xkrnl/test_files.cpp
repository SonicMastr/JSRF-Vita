#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/kernel.h>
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ | SYNCHRONIZE, p.get(), g(&iosb), FILE_SHARE_READ,
                       FILE_SYNCHRONOUS_IO_NONALERT | FILE_NON_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OPENED);
    char buf[8] = {};
    LARGE_INTEGER at{2};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&at)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "2345");
    // No offset: carry on from the file position, which the last read left at 6.
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 8, nullptr) == STATUS_SUCCESS);
    CHECK(iosb.Information == 4);
    CHECK(std::string(buf, 4) == "6789");
    CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 8, nullptr) == STATUS_END_OF_FILE);
    CHECK(iosb.Information == 0);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 1, nullptr) == STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(NtClose(h) == STATUS_SUCCESS);

    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN, 0) == STATUS_MEDIA_WRITE_PROTECTED);
    XPath fresh("\\??\\D:\\new.bin");
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, fresh.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_MEDIA_WRITE_PROTECTED);
    XPath missing("\\??\\D:\\nothere.bin");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, missing.get(), g(&iosb), 0, 0) == STATUS_OBJECT_NAME_NOT_FOUND);
    XPath missing_dir("\\??\\D:\\nodir\\x.bin");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, missing_dir.get(), g(&iosb), 0, 0) == STATUS_OBJECT_PATH_NOT_FOUND);
}

TEST_CASE("files on the hard disk: create, write, query, resize, rename and delete") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\save.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), nullptr, FILE_ATTRIBUTE_NORMAL, 0,
                         FILE_CREATE, FILE_SYNCHRONOUS_IO_NONALERT) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));   // partition 1 is <userdata>/hdd
    LARGE_INTEGER zero{0};
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g("hello", sizeof "hello"), 5, g(&zero)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 5);

    FILE_STANDARD_INFORMATION standard{};
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&standard), sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 5);
    CHECK(standard.AllocationSize.QuadPart == 16384);   // one 16 KB FATX cluster
    CHECK(standard.Directory == 0);
    FILE_POSITION_INFORMATION position{};
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&position), sizeof position, FilePositionInformation) == STATUS_SUCCESS);
    CHECK(position.CurrentByteOffset.QuadPart == 5);
    FILE_NETWORK_OPEN_INFORMATION open_info{};
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&open_info), sizeof open_info, FileNetworkOpenInformation) ==
            STATUS_SUCCESS);
    CHECK(open_info.EndOfFile.QuadPart == 5);
    CHECK(open_info.FileAttributes == FILE_ATTRIBUTE_NORMAL);
    CHECK(open_info.LastWriteTime.QuadPart > 0);
    CHECK(NtQueryInformationFile(h, g(&iosb), g(&standard), 4, FileStandardInformation) == STATUS_INFO_LENGTH_MISMATCH);
    CHECK(NtQueryInformationFile(h, g(&iosb), g(&standard), sizeof standard, 9 /* FileNameInformation */) ==
          STATUS_NOT_IMPLEMENTED);

    FILE_END_OF_FILE_INFORMATION eof{{2}};
    REQUIRE(NtSetInformationFile(h, g(&iosb), g(&eof), sizeof eof, FileEndOfFileInformation) == STATUS_SUCCESS);
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&standard), sizeof standard, FileStandardInformation) == STATUS_SUCCESS);
    CHECK(standard.EndOfFile.QuadPart == 2);

    XString new_name("\\??\\E:\\renamed.dat");
    FILE_RENAME_INFORMATION rename_info{FALSE, 0, *new_name.get()};
    REQUIRE(NtSetInformationFile(h, g(&iosb), g(&rename_info), sizeof rename_info, FileRenameInformation) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "save.dat"));
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));
    char buf[4] = {};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);   // still usable
    CHECK(std::string(buf, iosb.Information) == "he");

    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    REQUIRE(NtSetInformationFile(h, g(&iosb), g(&disposition), sizeof disposition, FileDispositionInformation) ==
            STATUS_SUCCESS);
    REQUIRE(NtClose(h) == STATUS_SUCCESS);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "renamed.dat"));   // deleted on close
}

TEST_CASE("create dispositions and directory options") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\a.bin");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);
    LARGE_INTEGER zero{0};
    NtWriteFile(h, 0, 0, 0, g(&iosb), g("xyz", sizeof "xyz"), 3, g(&zero));
    NtClose(h);
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) == STATUS_OBJECT_NAME_COLLISION);
    REQUIRE(NtCreateFile(g(&h), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_OVERWRITE_IF, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OVERWRITTEN);
    FILE_STANDARD_INFORMATION standard{};
    NtQueryInformationFile(h, g(&iosb), g(&standard), sizeof standard, FileStandardInformation);
    CHECK(standard.EndOfFile.QuadPart == 0);
    NtClose(h);

    XPath dir("\\??\\E:\\folder");
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, FILE_DIRECTORY_FILE) ==
            STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "hdd" / "folder"));
    NtClose(h);
    CHECK(NtOpenFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), 0, FILE_NON_DIRECTORY_FILE) == STATUS_FILE_IS_A_DIRECTORY);
    CHECK(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_NOT_A_DIRECTORY);
}

TEST_CASE("synchronous I/O signals the event and queues the completion routine (M2-D4)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "x.bin", "abc");
    XPath p("\\??\\D:\\x.bin");
    HANDLE h = 0, event = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    REQUIRE(NtCreateEvent(g(&event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    char buf[3];
    LARGE_INTEGER zero{0};
    g_apc_calls = 0;
    REQUIRE(NtReadFile(h, event, test_support::routine<&count_apc>(), 0, g(&iosb), g(buf, sizeof buf), 3, g(&zero)) == STATUS_SUCCESS);   // never PENDING
    CHECK(NtWaitForSingleObject(event, FALSE, g(&zero)) == STATUS_WAIT_0);
    CHECK(g_apc_calls == 0);   // runs in the next alertable wait, not before
    CHECK(NtWaitForSingleObjectEx(h, kUserMode, TRUE, g(&zero)) == STATUS_WAIT_0);   // a file handle is always signaled
    LARGE_INTEGER one_second = relative_ms(1000);
    KEVENT& never = test_support::GuestBlock::current()->object<KEVENT>();
    detail::init_dispatcher_header(never.Header, NotificationEvent, sizeof(KEVENT) / 4, 0);
    CHECK(KeWaitForSingleObject(g(&never), 0, kUserMode, TRUE, g(&one_second)) == STATUS_USER_APC);
    CHECK(g_apc_calls == 1);
    NtClose(event);
    NtClose(h);
}

TEST_CASE("NtQueryVolumeInformationFile reports each device's size") {
    KernelFixture f;
    link_drives();
    XPath cache("\\Device\\Harddisk0\\Partition3\\");   // the trailing '\\' makes it the root directory
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, cache.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(fs::is_directory(f.root / "userdata" / "cache" / "3"));   // made on first use
    FILE_FS_SIZE_INFORMATION size{};
    REQUIRE(NtQueryVolumeInformationFile(h, g(&iosb), g(&size), sizeof size, FileFsSizeInformation) == STATUS_SUCCESS);
    CHECK(size.BytesPerSector == 512);
    CHECK(size.SectorsPerAllocationUnit == 32);                 // 16 KB clusters
    CHECK(size.TotalAllocationUnits.QuadPart == 4096);          // 64 MB / 16 KB (spec M2 §4.5)
    CHECK(size.AvailableAllocationUnits.QuadPart == 4096);
    FILE_FS_FULL_SIZE_INFORMATION full{};
    REQUIRE(NtQueryVolumeInformationFile(h, g(&iosb), g(&full), sizeof full, FileFsFullSizeInformation) == STATUS_SUCCESS);
    CHECK(full.TotalAllocationUnits.QuadPart == 4096);
    CHECK(NtQueryVolumeInformationFile(h, g(&iosb), g(&size), sizeof size, 1 /* FileFsVolumeInformation */) ==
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), SYNCHRONIZE | FILE_READ_DATA, g(&attributes), g(&iosb), FILE_SHARE_READ | FILE_SHARE_WRITE,
                       0x00800021) == STATUS_SUCCESS);
    FILE_FS_SIZE_INFORMATION size{};
    REQUIRE(NtQueryVolumeInformationFile(h, g(&iosb), g(&size), sizeof size, FileFsSizeInformation) == STATUS_SUCCESS);
    CHECK(size.TotalAllocationUnits.QuadPart > 0);
    NtClose(h);
}

TEST_CASE("a RootDirectory handle that is not a file is refused with a type mismatch") {
    KernelFixture f;
    link_drives();
    HANDLE event = 0, h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateEvent(g(&event), nullptr, NotificationEvent, FALSE) == STATUS_SUCCESS);
    XString name("x");
    OBJECT_ATTRIBUTES under_event{event, name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, g(&under_event), g(&iosb), 0, 0) == STATUS_OBJECT_TYPE_MISMATCH);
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, 0x100) == STATUS_NOT_IMPLEMENTED);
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
    OBJECT_ATTRIBUTES attributes{HANDLE(-3), name.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, g(&attributes), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    char buf[4] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);
    CHECK(std::string(buf, 4) == "data");
    NtClose(h);

    // Any other root that is not an open directory fails the call.
    OBJECT_ATTRIBUTES bad_root{HANDLE(0x1234), name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, g(&bad_root), g(&iosb), FILE_SHARE_READ, 0) == STATUS_INVALID_HANDLE);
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
    char buf[4];
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
    char buf[4];
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 0, g(&zero)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0);
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);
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
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    XPath disc("\\??\\D:\\keep.bin");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, disc.get(), g(&iosb), 0, FILE_DELETE_ON_CLOSE) == STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(NtCreateFile(g(&h), GENERIC_READ | DELETE, disc.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN, FILE_DELETE_ON_CLOSE) ==
          STATUS_MEDIA_WRITE_PROTECTED);
    CHECK(fs::exists(f.root / "data" / "keep.bin"));

    // A COLLISION open with the flag must not delete the file that is already there.
    write_host_file(f.root / "userdata" / "hdd" / "mine.dat", "x");
    XPath mine("\\??\\E:\\mine.dat");
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, mine.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, FILE_DELETE_ON_CLOSE) ==
          STATUS_OBJECT_NAME_COLLISION);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "mine.dat"));

    // A successful open with the flag does delete on close.
    XPath temp("\\??\\E:\\temp.dat");
    REQUIRE(NtCreateFile(g(&h), GENERIC_WRITE | DELETE, temp.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE,
                         FILE_DELETE_ON_CLOSE) == STATUS_SUCCESS);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "temp.dat"));
    NtClose(h);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "temp.dat"));
}

TEST_CASE("a path cannot leave the device's host folder, whatever the host's separators") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "secret.txt", "outside");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    XPath slash("\\??\\D:\\Media/../../secret.txt");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, slash.get(), g(&iosb), 0, 0) == STATUS_OBJECT_NAME_INVALID);
    XPath hdd("\\??\\E:\\../../secret.txt");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, hdd.get(), g(&iosb), 0, 0) == STATUS_OBJECT_NAME_INVALID);
    XPath stream("\\??\\E:\\save.dat:hidden");
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, stream.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_OBJECT_NAME_INVALID);
    XPath device_name("\\??\\E:\\nul");
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, device_name.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN_IF, 0) ==
          STATUS_OBJECT_NAME_INVALID);
    // The same through RootDirectory = the DOS devices directory (what XAPI passes).
    XString dos_name("E:\\a/../../secret.txt");
    OBJECT_ATTRIBUTES attributes{dos_devices_directory(), dos_name.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, g(&attributes), g(&iosb), 0, 0) == STATUS_OBJECT_NAME_INVALID);
}

TEST_CASE("a DELETE-only open shares the file with other readers; a data-write open does not need to") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "old.dat", "x");
    XPath p("\\??\\E:\\old.dat");
    HANDLE reader = 0, deleter = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&reader), GENERIC_READ, p.get(), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    // XAPI's DeleteFile (0x00145D84) opens with access DELETE only (0x10000, share 7).
    REQUIRE(NtOpenFile(g(&deleter), DELETE, p.get(), g(&iosb), 7, 0) == STATUS_SUCCESS);
    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    REQUIRE(NtSetInformationFile(deleter, g(&iosb), g(&disposition), sizeof disposition, FileDispositionInformation) ==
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
    HANDLE a = 0, b = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&a), GENERIC_READ, p.get(), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(g(&b), GENERIC_READ, p.get(), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    char buf[4] = {};
    LARGE_INTEGER two{2};
    REQUIRE(NtReadFile(a, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 2, g(&two)) == STATUS_SUCCESS);
    CHECK(std::string(buf, 2) == "cd");
    REQUIRE(NtReadFile(b, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 2, nullptr) == STATUS_SUCCESS);   // b has its own position
    CHECK(std::string(buf, 2) == "ab");
    NtClose(a);
    NtClose(b);
}

TEST_CASE("unknown CreateOptions bits are refused with a warning (M2-D7)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "o.bin", "x");
    XPath p("\\??\\D:\\o.bin");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, 0x100) == STATUS_NOT_IMPLEMENTED);
    CHECK(h == 0);
    // The bits XAPI derives from the Win32 flags are all accepted (0x001455A3, 0x00145E7E, 0x0014A8D0).
    const ULONG known = FILE_WRITE_THROUGH | FILE_SEQUENTIAL_ONLY | FILE_NO_INTERMEDIATE_BUFFERING |
                        FILE_SYNCHRONOUS_IO_ALERT | FILE_SYNCHRONOUS_IO_NONALERT | FILE_RANDOM_ACCESS |
                        FILE_OPEN_FOR_BACKUP_INTENT;
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, p.get(), g(&iosb), 0, known) == STATUS_SUCCESS);
    NtClose(h);
}

TEST_CASE("ByteOffset: -2 is the file position, -1 appends to a write, other negative values are invalid") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\offsets.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    LARGE_INTEGER zero{0}, end{-1}, bad{-5}, position{-2};
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g("abc", sizeof "abc"), 3, g(&zero)) == STATUS_SUCCESS);
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g("def", sizeof "def"), 3, g(&end)) == STATUS_SUCCESS);
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g("ghi", sizeof "ghi"), 3, g(&position)) == STATUS_SUCCESS);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g("x", sizeof "x"), 1, g(&bad)) == STATUS_INVALID_PARAMETER);
    char buf[16] = {};
    CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 1, g(&end)) == STATUS_INVALID_PARAMETER);   // not for reads
    CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 1, g(&bad)) == STATUS_INVALID_PARAMETER);
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 9, g(&zero)) == STATUS_SUCCESS);
    CHECK(std::string(buf, iosb.Information) == "abcdefghi");
    NtClose(h);
}

TEST_CASE("FILE_SUPERSEDE empties a file, FILE_OVERWRITE needs one to exist") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "s.dat", "xyz");
    XPath p("\\??\\E:\\s.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_SUPERSEDE, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_SUPERSEDED);
    NtClose(h);
    CHECK(fs::file_size(f.root / "userdata" / "hdd" / "s.dat") == 0);
    XPath missing("\\??\\E:\\none.dat");
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, missing.get(), g(&iosb), nullptr, 0, 0, FILE_OVERWRITE, 0) ==
          STATUS_OBJECT_NAME_NOT_FOUND);
    REQUIRE(NtCreateFile(g(&h), GENERIC_WRITE, missing.get(), g(&iosb), nullptr, 0, 0, FILE_SUPERSEDE, 0) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_CREATED);   // nothing to supersede
    NtClose(h);
}

TEST_CASE("NtFlushBuffersFile succeeds on files and directories and rejects a closed handle") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\flush.dat"), dir("\\??\\E:\\");
    HANDLE file = 0, directory = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&file), GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(g(&directory), GENERIC_READ, dir.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtFlushBuffersFile(file, g(&iosb)) == STATUS_SUCCESS);
    CHECK(NtFlushBuffersFile(directory, g(&iosb)) == STATUS_SUCCESS);
    NtClose(file);
    CHECK(NtFlushBuffersFile(file, g(&iosb)) == STATUS_INVALID_HANDLE);
    NtClose(directory);
}

TEST_CASE("renaming onto an existing file needs ReplaceIfExists") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "from.dat", "from");
    write_host_file(f.root / "userdata" / "hdd" / "to.dat", "to");
    XPath p("\\??\\E:\\from.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
    XString target("\\??\\E:\\to.dat");
    FILE_RENAME_INFORMATION keep{FALSE, 0, *target.get()};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&keep), sizeof keep, FileRenameInformation) == STATUS_OBJECT_NAME_COLLISION);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "from.dat"));
    char buf[4] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 4, g(&zero)) == STATUS_SUCCESS);   // still open and usable
    CHECK(std::string(buf, iosb.Information) == "from");
    FILE_RENAME_INFORMATION replace{TRUE, 0, *target.get()};
    REQUIRE(NtSetInformationFile(h, g(&iosb), g(&replace), sizeof replace, FileRenameInformation) == STATUS_SUCCESS);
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
    HANDLE directory = 0, h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&directory), GENERIC_READ, dir.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    XString name("inside.txt");
    OBJECT_ATTRIBUTES relative{directory, name.get(), OBJ_CASE_INSENSITIVE};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, g(&relative), g(&iosb), 0, 0) == STATUS_SUCCESS);
    char buf[2] = {};
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 2, g(&zero)) == STATUS_SUCCESS);
    CHECK(std::string(buf, 2) == "in");
    // A file is not a directory.
    HANDLE file_root = h;
    XString other("x");
    OBJECT_ATTRIBUTES under_file{file_root, other.get(), OBJ_CASE_INSENSITIVE};
    HANDLE h2 = 0;
    CHECK(NtOpenFile(g(&h2), GENERIC_READ, g(&under_file), g(&iosb), 0, 0) == STATUS_NOT_A_DIRECTORY);
    NtClose(h);
    NtClose(directory);
    OBJECT_ATTRIBUTES closed{directory, other.get(), OBJ_CASE_INSENSITIVE};
    CHECK(NtOpenFile(g(&h2), GENERIC_READ, g(&closed), g(&iosb), 0, 0) == STATUS_INVALID_HANDLE);
}

TEST_CASE("a file whose host handle is gone (a failed rename reopen) fails reads and writes instead of crashing") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\gone.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    {
        detail::FileRef ref(detail::state(), h);
        REQUIRE(ref);
        xplat_file_close(ref->file);
        ref->file = nullptr;
    }
    char buf[2] = {};
    LARGE_INTEGER zero{0};
    CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 2, g(&zero)) == STATUS_FILE_CLOSED);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g(buf, sizeof buf), 2, g(&zero)) == STATUS_FILE_CLOSED);
    NtClose(h);
}

TEST_CASE("deleting a directory that is not empty is refused when the disposition is set") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "full" / "x.dat", "x");
    fs::create_directories(f.root / "userdata" / "hdd" / "empty");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    XPath full("\\??\\E:\\full"), empty("\\??\\E:\\empty");
    REQUIRE(NtOpenFile(g(&h), DELETE, full.get(), g(&iosb), 7, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtSetInformationFile(h, g(&iosb), g(&disposition), sizeof disposition, FileDispositionInformation) ==
          STATUS_DIRECTORY_NOT_EMPTY);
    NtClose(h);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "full" / "x.dat"));
    REQUIRE(NtOpenFile(g(&h), DELETE, empty.get(), g(&iosb), 7, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtSetInformationFile(h, g(&iosb), g(&disposition), sizeof disposition, FileDispositionInformation) ==
          STATUS_SUCCESS);
    NtClose(h);
    CHECK_FALSE(fs::exists(f.root / "userdata" / "hdd" / "empty"));
}

TEST_CASE("handles still open when the kernel is destroyed are closed, so the host files are released") {
    KernelFixture f;
    link_drives();
    XPath p("\\??\\E:\\open.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
            STATUS_SUCCESS);
    f.kernel.reset();   // a leaked host handle would keep the file locked on Windows
    std::error_code ec;
    fs::remove(f.root / "userdata" / "hdd" / "open.dat", ec);
    CHECK_FALSE(ec);
}

TEST_CASE("renaming onto a device or a drive root is refused, and the file stays (spec M2 §4.5)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "keep.dat", "keep");
    XPath p("\\??\\E:\\keep.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ | GENERIC_WRITE, p.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
    // ReplaceIfExists is set: an unchecked target would be handed to the host's rename as the partition's folder.
    for (const char* target : {"\\Device\\Harddisk0\\Partition1", "\\Device\\Harddisk0\\Partition1\\", "\\??\\E:\\"}) {
        XString name(target);
        FILE_RENAME_INFORMATION rename_info{TRUE, 0, *name.get()};
        INFO("target ", target);
        CHECK(NtSetInformationFile(h, g(&iosb), g(&rename_info), sizeof rename_info, FileRenameInformation) ==
              STATUS_INVALID_PARAMETER);
    }
    NtClose(h);
    CHECK(fs::exists(f.root / "userdata" / "hdd" / "keep.dat"));
}

// Status block rule (io_file.h, complete_io): once the handle is valid, a failure is also written to the status block.
TEST_CASE("a read, write or directory query that is refused still fills the status block (M2-D4)") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "userdata" / "hdd" / "folder" / "inside.txt", "in");
    HANDLE directory = 0, file = 0;
    IO_STATUS_BLOCK iosb{};
    XPath dir_path("\\??\\E:\\folder"), file_path("\\??\\E:\\folder\\inside.txt");
    REQUIRE(NtOpenFile(g(&directory), GENERIC_READ, dir_path.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    REQUIRE(NtOpenFile(g(&file), GENERIC_READ, file_path.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
    char buffer[64] = {};
    LARGE_INTEGER zero{0};
    const NTSTATUS untouched = 0x7EADBEEF;

    iosb.Status = untouched;
    CHECK(NtReadFile(directory, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), 4, g(&zero)) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(iosb.Status == STATUS_INVALID_DEVICE_REQUEST);
    iosb.Status = untouched;
    CHECK(NtWriteFile(directory, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), 4, g(&zero)) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(iosb.Status == STATUS_INVALID_DEVICE_REQUEST);
    iosb.Status = untouched;
    CHECK(NtQueryDirectoryFile(file, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                               nullptr, TRUE) == STATUS_INVALID_PARAMETER);
    CHECK(iosb.Status == STATUS_INVALID_PARAMETER);
    iosb.Status = untouched;
    CHECK(NtQueryDirectoryFile(directory, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, 0x7777, nullptr,
                               TRUE) == STATUS_NOT_IMPLEMENTED);
    CHECK(iosb.Status == STATUS_NOT_IMPLEMENTED);
    // A handle that is not open never reaches a file system: nothing is written.
    iosb.Status = untouched;
    CHECK(NtReadFile(HANDLE(0x7777), 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), 4, g(&zero)) ==
          STATUS_INVALID_HANDLE);
    CHECK(iosb.Status == untouched);
    NtClose(file);
    NtClose(directory);
}

// Spec M18-D0's scene signature: the last file the game opened names the scene a run is in.
TEST_CASE("M18-D0: the last opened file is the Xbox path of the last successful open of a file, not a directory") {
    KernelFixture f;
    link_drives();
    write_host_file(f.root / "data" / "Media" / "Stage" / "stg00.dat", "stage");
    XPath file("\\??\\D:\\Media\\Stage\\stg00.dat");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, file.get(), g(&iosb), FILE_SHARE_READ, FILE_NON_DIRECTORY_FILE) ==
            STATUS_SUCCESS);
    NtClose(h);
    CHECK(last_opened_file() == "\\??\\D:\\Media\\Stage\\stg00.dat");   // as the game gave it
    XPath dir("\\??\\E:\\saves");
    REQUIRE(NtCreateFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), nullptr, 0, 0, FILE_OPEN_IF, FILE_DIRECTORY_FILE) ==
            STATUS_SUCCESS);
    NtClose(h);
    XPath missing("\\??\\D:\\Media\\none.bin");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, missing.get(), g(&iosb), 0, 0) == STATUS_OBJECT_NAME_NOT_FOUND);
    CHECK(last_opened_file() == "\\??\\D:\\Media\\Stage\\stg00.dat");   // neither the directory nor the refused open
}
