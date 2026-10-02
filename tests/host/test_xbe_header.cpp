#include <doctest/doctest.h>
#include <windows.h>

#include <algorithm>
#include <cstring>
#include <vector>

#include "loader/xbe_header.h"

namespace {

constexpr uint32_t kPage = 0x1000;
constexpr uint32_t kOriginalNtOffset = 0x80;   // where the stand-in PE header puts its NT headers (e_lfanew)

// A read-only page holding a minimal valid PE header (what Windows maps for an exe): DOS header, then at e_lfanew
// the NT headers with one section and a full-size optional header, then that section header. Everything else is
// 0xCC so a stray read or write shows. All data directories are empty unless the caller sets one.
struct StandInPage {
    uint8_t* page = nullptr;

    explicit StandInPage(DWORD directory_rva = 0, DWORD directory_size = 0, bool with_mz = true) {
        page = static_cast<uint8_t*>(VirtualAlloc(nullptr, kPage, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        REQUIRE(page != nullptr);
        std::memset(page, 0xCC, kPage);
        std::memset(page, 0, kOriginalNtOffset + 0x200);
        auto* dos = reinterpret_cast<IMAGE_DOS_HEADER*>(page);
        dos->e_magic = with_mz ? IMAGE_DOS_SIGNATURE : 0x4141;
        dos->e_lfanew = kOriginalNtOffset;
        auto* nt = reinterpret_cast<IMAGE_NT_HEADERS32*>(page + kOriginalNtOffset);
        nt->Signature = IMAGE_NT_SIGNATURE;
        nt->FileHeader.Machine = IMAGE_FILE_MACHINE_I386;
        nt->FileHeader.NumberOfSections = 1;
        nt->FileHeader.SizeOfOptionalHeader = sizeof(IMAGE_OPTIONAL_HEADER32);
        nt->OptionalHeader.Magic = IMAGE_NT_OPTIONAL_HDR32_MAGIC;
        nt->OptionalHeader.NumberOfRvaAndSizes = IMAGE_NUMBEROF_DIRECTORY_ENTRIES;
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT] = {0x2000, 0x28};   // outside the page
        nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_DEBUG] = {directory_rva, directory_size};
        auto* section = IMAGE_FIRST_SECTION(nt);
        std::memcpy(section->Name, ".text", 5);
        section->VirtualAddress = 0x1000;
        section->Misc.VirtualSize = 0x500;
        DWORD old = 0;
        REQUIRE(VirtualProtect(page, kPage, PAGE_READONLY, &old));
    }
    ~StandInPage() { VirtualFree(page, 0, MEM_RELEASE); }
    StandInPage(const StandInPage&) = delete;
    StandInPage& operator=(const StandInPage&) = delete;

    static size_t nt_size() {
        return 4 + sizeof(IMAGE_FILE_HEADER) + sizeof(IMAGE_OPTIONAL_HEADER32) + sizeof(IMAGE_SECTION_HEADER);
    }
};

std::vector<uint8_t> fake_xbe_header(size_t size) {
    std::vector<uint8_t> header(size);
    for (size_t i = 0; i < size; ++i) header[i] = uint8_t(0x11 + i % 0x7B);   // distinct, never 0 or 0xCC
    header[0] = 'X';
    header[1] = 'B';
    return header;
}

}  // namespace

TEST_CASE("install_xbe_header makes the page the XBE header and a valid PE header for Windows") {
    StandInPage stand_in;
    uint8_t* const page = stand_in.page;
    const std::vector<uint8_t> original(page, page + kPage);
    const std::vector<uint8_t> header = fake_xbe_header(0x988);   // JSRF's size_of_headers (spec §4)

    std::vector<uint8_t> saved;
    std::string err;
    REQUIRE_MESSAGE(host::loader::install_xbe_header(page, header, saved, err), err);

    // The XBE header is where XAPI reads it, except for the two DOS fields.
    CHECK(std::memcmp(page + 0x40, header.data() + 0x40, header.size() - 0x40) == 0);
    CHECK(std::memcmp(page + 2, header.data() + 2, 0x3C - 2) == 0);   // rest of the magic, then the RSA signature
    CHECK(page[0] == 'M');
    CHECK(page[1] == 'Z');
    // e_lfanew points at a copy of the original NT headers, placed on the next 8-byte boundary after the header.
    uint32_t e_lfanew = 0;
    std::memcpy(&e_lfanew, page + 0x3C, sizeof e_lfanew);
    CHECK(e_lfanew == 0x988);   // already a multiple of 8
    REQUIRE(e_lfanew + StandInPage::nt_size() <= kPage);
    CHECK(std::memcmp(page + e_lfanew, original.data() + kOriginalNtOffset, StandInPage::nt_size()) == 0);
    // Everything after the copy is zero.
    CHECK(std::all_of(page + e_lfanew + StandInPage::nt_size(), page + kPage, [](uint8_t b) { return b == 0; }));
    // The page is left writable, and the saved copy is what was there before.
    MEMORY_BASIC_INFORMATION mbi{};
    REQUIRE(VirtualQuery(page, &mbi, sizeof mbi) != 0);
    CHECK(mbi.Protect == PAGE_READWRITE);
    CHECK(saved == original);
}

TEST_CASE("install_xbe_header aligns the NT header copy to 8 bytes") {
    StandInPage stand_in;
    const std::vector<uint8_t> header = fake_xbe_header(0x985);
    std::vector<uint8_t> saved;
    std::string err;
    REQUIRE_MESSAGE(host::loader::install_xbe_header(stand_in.page, header, saved, err), err);
    uint32_t e_lfanew = 0;
    std::memcpy(&e_lfanew, stand_in.page + 0x3C, sizeof e_lfanew);
    CHECK(e_lfanew == 0x988);
    CHECK(std::all_of(stand_in.page + 0x985, stand_in.page + 0x988, [](uint8_t b) { return b == 0; }));   // padding
}

TEST_CASE("install_xbe_header refuses, leaving the page untouched") {
    std::vector<uint8_t> saved;
    std::string err;

    SUBCASE("an XBE header larger than the page") {
        StandInPage stand_in;
        const std::vector<uint8_t> before(stand_in.page, stand_in.page + kPage);
        CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, fake_xbe_header(0x1001), saved, err));
        CHECK(err.find("does not fit") != std::string::npos);
        CHECK(std::equal(before.begin(), before.end(), stand_in.page));
    }
    SUBCASE("an XBE header too big to leave room for the NT headers") {
        StandInPage stand_in;
        const std::vector<uint8_t> before(stand_in.page, stand_in.page + kPage);
        CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, fake_xbe_header(0x1000 - 8), saved, err));
        CHECK(err.find("does not fit") != std::string::npos);
        CHECK(std::equal(before.begin(), before.end(), stand_in.page));
    }
    SUBCASE("an empty XBE header") {
        StandInPage stand_in;
        CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, {}, saved, err));
        CHECK(err.find("does not fit") != std::string::npos);
    }
    SUBCASE("a page that is not a PE header") {
        StandInPage stand_in(0, 0, /*with_mz=*/false);
        const std::vector<uint8_t> before(stand_in.page, stand_in.page + kPage);
        CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, fake_xbe_header(0x988), saved, err));
        CHECK(err.find("PE header") != std::string::npos);
        CHECK(std::equal(before.begin(), before.end(), stand_in.page));
    }
    SUBCASE("a data directory that points into the header page") {
        StandInPage stand_in(/*directory_rva=*/0x400, /*directory_size=*/0x20);
        const std::vector<uint8_t> before(stand_in.page, stand_in.page + kPage);
        CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, fake_xbe_header(0x988), saved, err));
        CHECK(err.find("data directory") != std::string::npos);
        CHECK(std::equal(before.begin(), before.end(), stand_in.page));
    }
}
