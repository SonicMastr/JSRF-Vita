#include <doctest/doctest.h>
#include <xkrnl/functions.h>
#include <xkrnl/status.h>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include "io_constants.h"
#include "io_file.h"
#include "kernel_fixture.h"

using namespace xkrnl;
namespace fs = std::filesystem;

namespace {
std::string entry_name(const uint8_t* buffer) {
    const auto* e = reinterpret_cast<const FILE_DIRECTORY_INFORMATION*>(buffer);
    return std::string(e->FileName, e->FileNameLength);
}
}  // namespace

TEST_CASE("wildcard_match: '*' and '?' without regard to case") {
    CHECK(detail::wildcard_match("*.AFS", "a.afs"));
    CHECK(detail::wildcard_match("?.afs", "B.AFS"));
    CHECK_FALSE(detail::wildcard_match("??.afs", "a.afs"));
    CHECK(detail::wildcard_match("*", "anything"));
    CHECK(detail::wildcard_match("a*c", "abbbc"));
    CHECK_FALSE(detail::wildcard_match("a*c", "ab"));
    CHECK(detail::wildcard_match("*.*", "x.y"));
}

TEST_CASE("NtQueryDirectoryFile skips names longer than FATX allows (42 characters)") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    const std::string longest(42, 'a'), too_long(43, 'b');
    std::ofstream(f.root / "data" / "short.txt", std::ios::binary) << "";
    std::ofstream(f.root / "data" / longest, std::ios::binary) << "";
    std::ofstream(f.root / "data" / too_long, std::ios::binary) << "";
    XPath dir("\\??\\D:\\");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), FILE_SHARE_READ, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    alignas(8) uint8_t buffer[0x200];
    std::vector<std::string> seen;
    XString all("*");
    NTSTATUS status = NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer,
                                           FileDirectoryInformation, all.get(), FALSE);
    while (status == STATUS_SUCCESS) {
        seen.push_back(entry_name(buffer));
        status = NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer,
                                      FileDirectoryInformation, nullptr, FALSE);
    }
    CHECK(status == STATUS_NO_MORE_FILES);
    REQUIRE(seen.size() == 2);
    CHECK(seen[0] == longest);
    CHECK(seen[1] == "short.txt");
    NtClose(h);
}

TEST_CASE("NtQueryDirectoryFile returns one matching entry per call, sorted, then no more files") {
    KernelFixture f;
    XString d("\\??\\D:"), cdrom("\\Device\\CdRom0");
    REQUIRE(IoCreateSymbolicLink(d.get(), cdrom.get()) == STATUS_SUCCESS);
    const fs::path media = f.root / "data" / "Media";
    fs::create_directories(media / "sub");
    std::ofstream(media / "a.afs", std::ios::binary) << "1234";
    std::ofstream(media / "B.AFS", std::ios::binary) << "5";
    std::ofstream(media / "c.txt", std::ios::binary) << "";

    XPath dir("\\??\\D:\\Media");
    HANDLE h = 0;
    IO_STATUS_BLOCK iosb{};
    REQUIRE(NtOpenFile(g(&h), GENERIC_READ, dir.get(), g(&iosb), FILE_SHARE_READ, FILE_DIRECTORY_FILE) == STATUS_SUCCESS);
    alignas(8) uint8_t buffer[0x200];
    XString mask("*.afs");
    REQUIRE(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                 mask.get(), FALSE) == STATUS_SUCCESS);
    const auto* e = reinterpret_cast<const FILE_DIRECTORY_INFORMATION*>(buffer);
    CHECK(entry_name(buffer) == "a.afs");
    CHECK(e->EndOfFile.QuadPart == 4);
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_READONLY) != 0);   // the disc is read-only
    CHECK(iosb.Information == offsetof(FILE_DIRECTORY_INFORMATION, FileName) + 5);
    // Later calls keep the first call's mask.
    REQUIRE(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                 nullptr, FALSE) == STATUS_SUCCESS);
    CHECK(entry_name(buffer) == "B.AFS");
    CHECK(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                               nullptr, FALSE) == STATUS_NO_MORE_FILES);

    // Restart with every name; a buffer too small for the next name does not consume the entry.
    XString all("*");
    const ULONG too_small = ULONG(offsetof(FILE_DIRECTORY_INFORMATION, FileName) + 2);
    CHECK(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), too_small, FileDirectoryInformation,
                               all.get(), TRUE) == STATUS_BUFFER_OVERFLOW);
    REQUIRE(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                                 nullptr, FALSE) == STATUS_SUCCESS);
    CHECK(entry_name(buffer) == "a.afs");
    for (const char* expected : {"B.AFS", "c.txt", "sub"}) {
        REQUIRE(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer,
                                     FileDirectoryInformation, nullptr, FALSE) == STATUS_SUCCESS);
        CHECK(entry_name(buffer) == expected);
    }
    CHECK((e->FileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0);   // "sub"

    XString none("*.zzz");
    CHECK(NtQueryDirectoryFile(h, 0, 0, 0, g(&iosb), g(buffer, sizeof buffer), sizeof buffer, FileDirectoryInformation,
                               none.get(), TRUE) == STATUS_NO_SUCH_FILE);   // nothing matched at all
    NtClose(h);
}
