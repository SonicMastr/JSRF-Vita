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

    // Changes bytes of the stand-in header after construction (the page is read-only, so lift that briefly).
    void poke(size_t offset, const void* bytes, size_t length) {
        DWORD old = 0;
        REQUIRE(VirtualProtect(page, kPage, PAGE_READWRITE, &old));
        std::memcpy(page + offset, bytes, length);
        REQUIRE(VirtualProtect(page, kPage, PAGE_READONLY, &old));
    }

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

namespace {

// Runs install_xbe_header on a stand-in page that should be refused, and checks the error text, that the page bytes
// are unchanged and that its protection is still read-only.
void check_refused(StandInPage& stand_in, const std::vector<uint8_t>& header, const char* expected_error) {
    const std::vector<uint8_t> before(stand_in.page, stand_in.page + kPage);
    std::vector<uint8_t> saved;
    std::string err;
    CHECK_FALSE(host::loader::install_xbe_header(stand_in.page, header, saved, err));
    CHECK_MESSAGE(err.find(expected_error) != std::string::npos, err);
    CHECK(std::equal(before.begin(), before.end(), stand_in.page));
    MEMORY_BASIC_INFORMATION mbi{};
    REQUIRE(VirtualQuery(stand_in.page, &mbi, sizeof mbi) != 0);
    CHECK(mbi.Protect == PAGE_READONLY);
}

}  // namespace

TEST_CASE("install_xbe_header refuses, leaving the page and its protection untouched") {
    SUBCASE("an XBE header larger than the page") {
        StandInPage stand_in;
        check_refused(stand_in, fake_xbe_header(0x1001), "does not fit");
    }
    SUBCASE("an XBE header too big to leave room for the NT headers") {
        StandInPage stand_in;
        check_refused(stand_in, fake_xbe_header(0x1000 - 8), "does not fit");
    }
    SUBCASE("an empty XBE header") {
        StandInPage stand_in;
        check_refused(stand_in, {}, "does not fit");
    }
    SUBCASE("an XBE header smaller than the DOS header") {
        StandInPage stand_in;
        check_refused(stand_in, fake_xbe_header(0x20), "DOS header");
    }
    SUBCASE("a page without MZ") {
        StandInPage stand_in(0, 0, /*with_mz=*/false);
        check_refused(stand_in, fake_xbe_header(0x988), "PE header");
    }
    SUBCASE("a page without the PE signature") {
        StandInPage stand_in;
        const uint32_t not_pe = 0x00004550 + 1;   // one past "PE", so not the signature
        stand_in.poke(kOriginalNtOffset, &not_pe, sizeof not_pe);
        check_refused(stand_in, fake_xbe_header(0x988), "PE header");
    }
    SUBCASE("an e_lfanew outside the page") {
        StandInPage stand_in;
        const uint32_t far_away = 0x2000;
        stand_in.poke(0x3C, &far_away, sizeof far_away);
        check_refused(stand_in, fake_xbe_header(0x988), "PE header");
    }
    SUBCASE("a negative e_lfanew") {
        StandInPage stand_in;
        const uint32_t negative = 0xFFFFFFF0u;
        stand_in.poke(0x3C, &negative, sizeof negative);
        check_refused(stand_in, fake_xbe_header(0x988), "PE header");
    }
    SUBCASE("an e_lfanew at the end of the page, with no room for the file header") {
        StandInPage stand_in;
        const uint32_t at_end = 0xFE8;
        stand_in.poke(0x3C, &at_end, sizeof at_end);
        check_refused(stand_in, fake_xbe_header(0x988), "PE header");
    }
    SUBCASE("a header whose optional header is not PE32") {
        StandInPage stand_in;
        const uint16_t pe32_plus = IMAGE_NT_OPTIONAL_HDR64_MAGIC;
        stand_in.poke(kOriginalNtOffset + 4 + sizeof(IMAGE_FILE_HEADER), &pe32_plus, sizeof pe32_plus);
        check_refused(stand_in, fake_xbe_header(0x988), "PE32");
    }
    SUBCASE("a header with no optional header at all, at the end of the page") {
        StandInPage stand_in;
        const uint32_t at_end = 0xFE8;   // PE signature + file header fill the page to its last byte
        stand_in.poke(0x3C, &at_end, sizeof at_end);
        const uint32_t signature = IMAGE_NT_SIGNATURE;
        stand_in.poke(at_end, &signature, sizeof signature);
        const uint8_t zeros[sizeof(IMAGE_FILE_HEADER)] = {};   // NumberOfSections 0, SizeOfOptionalHeader 0
        stand_in.poke(at_end + 4, zeros, sizeof zeros);
        check_refused(stand_in, fake_xbe_header(0x988), "PE32");
    }
    SUBCASE("a data directory that points into the header page") {
        StandInPage stand_in(/*directory_rva=*/0x400, /*directory_size=*/0x20);
        check_refused(stand_in, fake_xbe_header(0x988), "data directory");
    }
}
