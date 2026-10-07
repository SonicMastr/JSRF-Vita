// Raw disk and volume access (spec M2 §4.5): what XMountUtilityDrive (0x00146766) does to set up and format the cache
// partition, step by step, as the guest does it.
#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

#include "io_constants.h"
#include "../directory_link.h"
#include "io_raw.h"
#include "kernel_fixture.h"
#include "kernel_state.h"

using namespace xkrnl;
namespace fs = std::filesystem;

namespace {

// XapiSelectCachePartition's NtOpenFile of the whole disk (the function is 0x00146562, the call is at 0x0014659F):
// access 0xC0100000 (GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE), share 3, options 0x10.
NTSTATUS open_partition0(HANDLE& h, IO_STATUS_BLOCK& iosb) {
    XPath disk("\\Device\\Harddisk0\\Partition0");
    return NtOpenFile(g(&h), GENERIC_READ | GENERIC_WRITE | SYNCHRONIZE, disk.get(), g(&iosb),
                      FILE_SHARE_READ | FILE_SHARE_WRITE, FILE_SYNCHRONOUS_IO_ALERT);
}

// xapi__FUN_0014AF17's NtOpenFile of the raw volume (0x0014AF44): access 0x100003 (SYNCHRONIZE | FILE_READ_DATA |
// FILE_WRITE_DATA), share 0, options 0x18.
NTSTATUS open_like_format(const char* path, HANDLE& h, IO_STATUS_BLOCK& iosb) {
    XPath volume(path);
    return NtOpenFile(g(&h), SYNCHRONIZE | FILE_READ_DATA | FILE_WRITE_DATA, volume.get(), g(&iosb), 0,
                      FILE_SYNCHRONOUS_IO_ALERT | FILE_NO_INTERMEDIATE_BUFFERING);
}

}  // namespace

TEST_CASE("XapiSelectCachePartition's disk table: read 0x200 at 0x800, write it back, reopen, read it again") {
    KernelFixture f;
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    CHECK(iosb.Information == FILE_OPENED);
    CHECK(fs::exists(f.root / "userdata" / "partition0.bin"));   // created on first open

    uint8_t table[0x200];
    std::memset(table, 0xEE, sizeof table);
    LARGE_INTEGER at{0x800};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(table, sizeof table), sizeof table, g(&at)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0x200);   // a disk always returns the full length: zeros on a fresh disk
    for (uint8_t b : table) REQUIRE(b == 0);

    for (size_t i = 0; i < sizeof table; ++i) table[i] = uint8_t(i * 7 + 1);
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(table, sizeof table), sizeof table, g(&at)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0x200);
    CHECK(NtClose(h) == STATUS_SUCCESS);

    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    uint8_t again[0x200] = {};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(again, sizeof again), sizeof again, g(&at)) == STATUS_SUCCESS);
    CHECK(std::memcmp(table, again, sizeof table) == 0);
    // Bytes the host file does not have yet read as zeros: before the table, and far past the end of the file.
    LARGE_INTEGER start{0}, far_away{1 << 20};
    uint8_t zeros[0x200];
    std::memset(zeros, 0xEE, sizeof zeros);
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(zeros, sizeof zeros), sizeof zeros, g(&start)) == STATUS_SUCCESS);
    for (uint8_t b : zeros) REQUIRE(b == 0);
    std::memset(zeros, 0xEE, sizeof zeros);
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(zeros, sizeof zeros), sizeof zeros, g(&far_away)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0x200);
    for (uint8_t b : zeros) REQUIRE(b == 0);
    NtClose(h);
}

TEST_CASE("Partition0 has no file system, and the disk file cannot be deleted, renamed or resized through a handle") {
    KernelFixture f;
    XPath root_dir("\\Device\\Harddisk0\\Partition0\\"), below("\\Device\\Harddisk0\\Partition0\\x.bin");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    CHECK(NtOpenFile(g(&h), GENERIC_READ, root_dir.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_OBJECT_PATH_NOT_FOUND);
    CHECK(NtCreateFile(g(&h), GENERIC_WRITE, below.get(), g(&iosb), nullptr, 0, 0, FILE_CREATE, 0) ==
          STATUS_OBJECT_PATH_NOT_FOUND);

    XPath disk("\\Device\\Harddisk0\\Partition0");
    CHECK(NtOpenFile(g(&h), GENERIC_READ, disk.get(), g(&iosb), 0, FILE_DELETE_ON_CLOSE) == STATUS_INVALID_PARAMETER);
    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    FILE_DISPOSITION_INFORMATION disposition{TRUE};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&disposition), sizeof disposition, FileDispositionInformation) ==
          STATUS_INVALID_DEVICE_REQUEST);
    FILE_END_OF_FILE_INFORMATION eof{{0}};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&eof), sizeof eof, FileEndOfFileInformation) == STATUS_INVALID_DEVICE_REQUEST);
    XString new_name("\\Device\\Harddisk0\\Partition0");
    FILE_RENAME_INFORMATION rename_info{TRUE, 0, *new_name.get()};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&rename_info), sizeof rename_info, FileRenameInformation) ==
          STATUS_INVALID_DEVICE_REQUEST);
    NtClose(h);
    CHECK(fs::exists(f.root / "userdata" / "partition0.bin"));
}

TEST_CASE("a path without a trailing backslash opens the volume itself, with one it opens the root directory") {
    KernelFixture f;
    XString z("\\??\\Z:"), cache("\\Device\\Harddisk0\\Partition3");
    REQUIRE(IoCreateSymbolicLink(z.get(), cache.get()) == STATUS_SUCCESS);
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    alignas(8) uint8_t buffer[0x200];
    for (const char* raw_path : {"\\Device\\Harddisk0\\Partition3", "\\??\\Z:"}) {
        XPath raw(raw_path);
        REQUIRE(NtOpenFile(g(&h), GENERIC_READ | SYNCHRONIZE, raw.get(), g(&iosb), 0, 0) == STATUS_SUCCESS);
        uint8_t data[16];
        std::memset(data, 0xEE, sizeof data);
        LARGE_INTEGER zero{0};
        REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(data, sizeof data), sizeof data, g(&zero)) == STATUS_SUCCESS);
        for (uint8_t b : data) REQUIRE(b == 0);   // a volume with nothing in it reads as zeros
        CHECK(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                   nullptr, FALSE) == STATUS_INVALID_PARAMETER);   // it is not a directory
        NtClose(h);
        // A volume is not a directory either way round.
        CHECK(NtOpenFile(g(&h), GENERIC_READ, raw.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_NOT_A_DIRECTORY);
    }
    for (const char* dir_path : {"\\Device\\Harddisk0\\Partition3\\", "\\??\\Z:\\"}) {
        XPath dir(dir_path);
        REQUIRE(NtOpenFile(g(&h), GENERIC_READ | SYNCHRONIZE, dir.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
        CHECK(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                   nullptr, FALSE) == STATUS_NO_SUCH_FILE);   // an empty root directory
        LARGE_INTEGER zero{0};
        char one = 0;
        CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(&one), 1, g(&zero)) == STATUS_INVALID_DEVICE_REQUEST);
        NtClose(h);
    }
}

TEST_CASE("the IOCTLs xapi__FUN_0014AF17 sends describe the device (0x0014AF7A, 0x0014AFB6)") {
    KernelFixture f;
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);

    // NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), 0x70000, 0, 0, g(&geometry), 0x18)
    DISK_GEOMETRY geometry{};
    REQUIRE(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_DRIVE_GEOMETRY, 0, 0,
                                  g(&geometry), sizeof geometry) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0x18);
    CHECK(geometry.BytesPerSector == 512);   // XAPI reads this at +0x14
    CHECK(geometry.MediaType == detail::kFixedMedia);
    CHECK(geometry.SectorsPerTrack == detail::kSectorsPerTrack);
    CHECK(geometry.TracksPerCylinder == detail::kTracksPerCylinder);
    const int64_t cylinder_bytes = int64_t(geometry.BytesPerSector) * geometry.SectorsPerTrack * geometry.TracksPerCylinder;
    const int64_t cache_bytes = 64ll << 20;
    CHECK(geometry.Cylinders.QuadPart * cylinder_bytes >= cache_bytes);          // the geometry covers the device
    CHECK((geometry.Cylinders.QuadPart - 1) * cylinder_bytes < cache_bytes);     // with no whole cylinder to spare

    // NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), 0x74004, 0, 0, g(&partition), 0x20)
    PARTITION_INFORMATION partition{};
    REQUIRE(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_PARTITION_INFO, 0, 0,
                                  g(&partition), sizeof partition) == STATUS_SUCCESS);
    CHECK(iosb.Information == 0x20);
    CHECK(partition.PartitionLength.QuadPart == cache_bytes);   // XAPI reads this at +8
    CHECK(partition.PartitionNumber == 3);
    CHECK(partition.StartingOffset.QuadPart == 0);              // nothing reads it
    NtClose(h);

    // The whole disk and partition 1 report their own sizes.
    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    REQUIRE(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_PARTITION_INFO, 0, 0,
                                  g(&partition), sizeof partition) == STATUS_SUCCESS);
    CHECK(partition.PartitionLength.QuadPart == (8ll << 30));
    NtClose(h);
}

TEST_CASE("IOCTL errors: small output buffer, unknown code, a handle that is not a raw device") {
    KernelFixture f;
    HANDLE h = 0, dir = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    DISK_GEOMETRY geometry{};
    PARTITION_INFORMATION partition{};
    CHECK(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_DRIVE_GEOMETRY, 0, 0,
                                g(&geometry), sizeof geometry - 1) == STATUS_BUFFER_TOO_SMALL);
    CHECK(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_PARTITION_INFO, 0, 0,
                                g(&partition), sizeof partition - 1) == STATUS_BUFFER_TOO_SMALL);
    CHECK(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), 0x12345, 0, 0, g(&geometry), sizeof geometry) ==
          STATUS_NOT_IMPLEMENTED);
    CHECK(NtFsControlFile(h, 0, 0, 0, g(&iosb), 0x12345, 0, 0, 0, 0) ==
          STATUS_NOT_IMPLEMENTED);
    NtClose(h);

    XPath root_dir("\\Device\\Harddisk0\\Partition3\\");
    REQUIRE(NtOpenFile(g(&dir), GENERIC_READ, root_dir.get(), g(&iosb), 0, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    CHECK(NtDeviceIoControlFile(dir, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_DRIVE_GEOMETRY, 0, 0,
                                g(&geometry), sizeof geometry) == STATUS_INVALID_DEVICE_REQUEST);
    CHECK(NtFsControlFile(dir, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
          STATUS_INVALID_DEVICE_REQUEST);
    NtClose(dir);
    CHECK(NtDeviceIoControlFile(h, 0, 0, 0, g(&iosb), IOCTL_DISK_GET_DRIVE_GEOMETRY, 0, 0,
                                g(&geometry), sizeof geometry) == STATUS_INVALID_HANDLE);   // closed
}

TEST_CASE("formatting a cache partition: raw writes, then FSCTL_DISMOUNT_VOLUME empties its folder (0x0014B20A)") {
    {
        std::lock_guard<std::mutex> guard(g_log_lock);
        g_log.clear();
    }
    KernelFixture f(HostHooks{nullptr, &capture_log});
    const fs::path cache = f.root / "userdata" / "cache" / "3";
    write_host_file(cache / "old.dat", "old");
    write_host_file(cache / "sub" / "deeper.dat", "deeper");

    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    // The superblock, the FAT and the root directory are written from offset 0 in 4096-byte pieces; the volume
    // takes and discards them.
    std::vector<uint8_t> chunk(4096, 0xFF);
    LARGE_INTEGER at{0};
    for (int i = 0; i < 3; ++i, at.QuadPart += 4096) {
        REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(chunk.data(), chunk.size()), ULONG(chunk.size()), g(&at)) ==
                STATUS_SUCCESS);
        CHECK(iosb.Information == 4096);
    }
    CHECK(fs::exists(cache / "old.dat"));   // nothing happens until the volume is dismounted

    // NtFsControlFile(h, 0, 0, 0, g(&iosb), 0x00090020, 0, 0, 0, 0)
    REQUIRE(NtFsControlFile(h, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
            STATUS_SUCCESS);
    CHECK(fs::is_directory(cache));
    CHECK(fs::is_empty(cache));
    CHECK(count_log_lines_starting_with("format \\Device\\Harddisk0\\Partition3: emptied ") == 1);

    // The format is done: files made afterwards survive another dismount through the same handle.
    write_host_file(cache / "new.dat", "new");
    REQUIRE(NtFsControlFile(h, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
            STATUS_SUCCESS);
    CHECK(fs::exists(cache / "new.dat"));
    CHECK(count_log_lines_starting_with("format ") == 1);
    NtClose(h);
}

TEST_CASE("a format touches only its own partition's folder") {
    KernelFixture f;
    const fs::path userdata = f.root / "userdata";
    write_host_file(userdata / "cache" / "3" / "mine.dat", "mine");
    write_host_file(userdata / "cache" / "4" / "neighbour.dat", "neighbour");
    write_host_file(userdata / "cache" / "5" / "other" / "deep.dat", "deep");
    write_host_file(userdata / "hdd" / "save.dat", "save");
    write_host_file(userdata / "stray.txt", "directly in userdata");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    // The whole disk file is made by opening it; give it contents a format must not disturb.
    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    LARGE_INTEGER at{0x800};
    char table[8] = "TABLE!!";
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(table, sizeof table), sizeof table, g(&at)) == STATUS_SUCCESS);
    NtClose(h);

    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    std::vector<uint8_t> chunk(4096, 0xFF);
    LARGE_INTEGER zero{0};
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(chunk.data(), chunk.size()), ULONG(chunk.size()), g(&zero)) == STATUS_SUCCESS);
    REQUIRE(NtFsControlFile(h, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
            STATUS_SUCCESS);
    NtClose(h);

    CHECK(fs::is_empty(userdata / "cache" / "3"));
    CHECK(fs::exists(userdata / "cache" / "4" / "neighbour.dat"));
    CHECK(fs::exists(userdata / "cache" / "5" / "other" / "deep.dat"));
    CHECK(fs::exists(userdata / "hdd" / "save.dat"));
    CHECK(fs::exists(userdata / "stray.txt"));
    CHECK(fs::exists(userdata / "partition0.bin"));
    REQUIRE(open_partition0(h, iosb) == STATUS_SUCCESS);
    char again[8] = {};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(again, sizeof again), sizeof again, g(&at)) == STATUS_SUCCESS);
    CHECK(std::string(again, 7) == "TABLE!!");   // the disk's contents are untouched
    NtClose(h);
}

TEST_CASE("a format removes a directory link inside the partition without following it") {
    KernelFixture f;
    const fs::path userdata = f.root / "userdata";
    const fs::path outside = f.root / "outside";
    write_host_file(outside / "precious.dat", "precious");
    write_host_file(outside / "deeper" / "also.dat", "also");
    write_host_file(userdata / "cache" / "3" / "mine.dat", "mine");
    if (!make_directory_link(userdata / "cache" / "3" / "link", outside)) {
        MESSAGE("cannot create a symbolic link or a junction here; skipping");
        return;
    }
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    std::vector<uint8_t> chunk(4096, 0xFF);
    LARGE_INTEGER zero{0};
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(chunk.data(), chunk.size()), ULONG(chunk.size()), g(&zero)) == STATUS_SUCCESS);
    CHECK(NtFsControlFile(h, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
          STATUS_SUCCESS);
    NtClose(h);
    CHECK(fs::exists(outside / "precious.dat"));          // the link's target is untouched
    CHECK(fs::exists(outside / "deeper" / "also.dat"));
    CHECK(fs::is_empty(userdata / "cache" / "3"));        // the link itself is gone, with everything else
}

TEST_CASE("a raw handle answers no file information except its position") {
    KernelFixture f;
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    FILE_STANDARD_INFORMATION standard{};
    FILE_BASIC_INFORMATION basic{};
    FILE_NETWORK_OPEN_INFORMATION network{};
    CHECK(NtQueryInformationFile(h, g(&iosb), g(&standard), sizeof standard, FileStandardInformation) ==
          STATUS_INVALID_DEVICE_REQUEST);
    CHECK(NtQueryInformationFile(h, g(&iosb), g(&basic), sizeof basic, FileBasicInformation) ==
          STATUS_INVALID_DEVICE_REQUEST);
    CHECK(NtQueryInformationFile(h, g(&iosb), g(&network), sizeof network, FileNetworkOpenInformation) ==
          STATUS_INVALID_DEVICE_REQUEST);
    FILE_POSITION_INFORMATION position{};
    std::vector<uint8_t> chunk(512, 0);
    LARGE_INTEGER at{512};
    REQUIRE(NtWriteFile(h, 0, 0, 0, g(&iosb), g(chunk.data(), chunk.size()), ULONG(chunk.size()), g(&at)) == STATUS_SUCCESS);
    REQUIRE(NtQueryInformationFile(h, g(&iosb), g(&position), sizeof position, FilePositionInformation) == STATUS_SUCCESS);
    CHECK(position.CurrentByteOffset.QuadPart == 1024);
    FILE_POSITION_INFORMATION start{{0}};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&start), sizeof start, FilePositionInformation) == STATUS_SUCCESS);
    FILE_BASIC_INFORMATION times{};
    CHECK(NtSetInformationFile(h, g(&iosb), g(&times), sizeof times, FileBasicInformation) == STATUS_INVALID_DEVICE_REQUEST);
    NtClose(h);
}

TEST_CASE("dismounting a volume nothing was written to leaves its folder alone") {
    KernelFixture f;
    const fs::path cache = f.root / "userdata" / "cache" / "4";
    write_host_file(cache / "keep.dat", "keep");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition4", h, iosb) == STATUS_SUCCESS);
    REQUIRE(NtFsControlFile(h, 0, 0, 0, g(&iosb), FSCTL_DISMOUNT_VOLUME, 0, 0, 0, 0) ==
            STATUS_SUCCESS);
    CHECK(fs::exists(cache / "keep.dat"));
    NtClose(h);
}

TEST_CASE("the disc's raw volume reads zeros and refuses writes; a raw volume ends where the device ends") {
    KernelFixture f;
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    XPath disc("\\Device\\CdRom0");
    CHECK(NtOpenFile(g(&h), GENERIC_READ | GENERIC_WRITE, disc.get(), g(&iosb), 0, 0) == STATUS_MEDIA_WRITE_PROTECTED);
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, disc.get(), g(&iosb), FILE_SHARE_READ, 0) == STATUS_SUCCESS);
    uint8_t data[8];
    std::memset(data, 0xEE, sizeof data);
    LARGE_INTEGER zero{0};
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(data, sizeof data), sizeof data, g(&zero)) == STATUS_SUCCESS);
    for (uint8_t b : data) CHECK(b == 0);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g(data, sizeof data), sizeof data, g(&zero)) == STATUS_MEDIA_WRITE_PROTECTED);
    NtClose(h);

    REQUIRE(open_like_format("\\Device\\Harddisk0\\Partition3", h, iosb) == STATUS_SUCCESS);
    LARGE_INTEGER last_sector{(64ll << 20) - 512}, end{64ll << 20}, append{-1};
    uint8_t sector[512];
    REQUIRE(NtReadFile(h, 0, 0, 0, g(&iosb), g(sector, sizeof sector), sizeof sector, g(&last_sector)) == STATUS_SUCCESS);
    CHECK(iosb.Information == 512);
    CHECK(NtReadFile(h, 0, 0, 0, g(&iosb), g(sector, sizeof sector), sizeof sector, g(&end)) == STATUS_END_OF_FILE);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g(sector, sizeof sector), sizeof sector, g(&end)) == STATUS_DISK_FULL);
    CHECK(NtWriteFile(h, 0, 0, 0, g(&iosb), g(sector, sizeof sector), sizeof sector, g(&append)) == STATUS_INVALID_PARAMETER);
    NtClose(h);
}
