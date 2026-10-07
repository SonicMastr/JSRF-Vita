// The data loader's handlers for the title (type 20), the logo (type 22) and the graffiti mark textures (type 24)
// (game/src/media/title.cpp, logo.cpp, mark.cpp), and the part-table relocation 0x0006EA40 (relocate.cpp).
#include <doctest/doctest.h>

#include <cstdint>

#include "crt/malloc.h"
#include "media/media.h"
#include "media_fixture.h"

namespace ld = game::media;
using test_support::FakeKernel;
using test_support::MediaFixture;

// --- Type 24: mark textures ---

TEST_CASE("media: mark_begin restarts the load of one file; is_loaded and get follow mark_loaded") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    l.mark_state = 2;
    l.mark_loaded = 1;
    l.mark_file = 0x00345000;
    CHECK(ld::mark_get(&l, 0, 0, 0) == MediaFixture::kLoader + 0x1874);
    CHECK(ld::mark_begin(&l, 0x2A) == 1u);
    CHECK(l.mark_state == 0u);
    CHECK(l.mark_loaded == 0u);
    CHECK(l.mark_index == 0x2Au);
    CHECK(l.mark_file == 0x00345000u);   // untouched
    CHECK(ld::mark_is_loaded(&l, 9) == 0u);
    CHECK(ld::mark_get(&l, 1, 2, 3) == 0u);
    l.mark_loaded = 0x80000001;   // the whole dword, not a flag
    CHECK(ld::mark_is_loaded(&l, 0) == 0x80000001u);
    CHECK(ld::mark_get(&l, 0, 0, 0) == MediaFixture::kLoader + 0x1874);
}

TEST_CASE("media: mark_release clears mark_loaded and returns VirtualFree's result for the file") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    l.mark_file = f.virtual_block();
    l.mark_loaded = 1;
    const xmem::GuestAddr file = l.mark_file;
    f.kernel.calls.clear();
    CHECK(ld::mark_release(&l, 0) == 1u);
    CHECK(l.mark_loaded == 0u);
    CHECK(l.mark_file == file);   // not cleared
    REQUIRE(f.kernel.calls.size() == 1);
    CHECK(f.kernel.calls[0] == "free " + FakeKernel::hex(file) + " 0x00000000 0x00008000");
    // Released already: the kernel refuses, so VirtualFree returns FALSE (and sets the last error).
    CHECK(ld::mark_release(&l, 0) == 0u);
    CHECK(f.kernel.last_error != 0u);
}

// --- Type 22: the logo ---

TEST_CASE("media: the logo is loaded when logo_parts_loaded is 2 or more (unsigned)") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    l.logo_parts[0] = 0x11111111;
    l.logo_parts[1] = 0x22222222;
    f.at<uint32_t>(MediaFixture::kLoader + 0x17F4) = 0x55555555;   // logo_parts[5]
    f.at<uint32_t>(MediaFixture::kLoader + 0x17DC) = 0x66666666;   // logo_parts[-1]
    for (uint32_t loaded : {0u, 1u}) {
        l.logo_parts_loaded = loaded;
        l.logo_state = 7;
        CHECK(ld::logo_begin(&l, 0) == 1u);
        CHECK(l.logo_state == 0u);
        CHECK(ld::logo_is_loaded(&l, 0) == 0u);
        CHECK(ld::logo_get(&l, 0, 0, 0) == 0u);
    }
    for (uint32_t loaded : {2u, 3u, 0xFFFFFFFFu}) {
        l.logo_parts_loaded = loaded;
        l.logo_state = 7;
        CHECK(ld::logo_begin(&l, 0) == 1u);
        CHECK(l.logo_state == 2u);
        CHECK(ld::logo_is_loaded(&l, 0) == 1u);
        CHECK(ld::logo_get(&l, 0, 9, 9) == 0x11111111u);
        CHECK(ld::logo_get(&l, 1, 0, 0) == 0x22222222u);
        CHECK(ld::logo_get(&l, 5, 0, 0) == 0x55555555u);           // no bounds check
        CHECK(ld::logo_get(&l, 0xFFFFFFFF, 0, 0) == 0x66666666u);  // the index wraps in 32 bits
    }
}

// --- Type 20: the title ---

TEST_CASE("media: title_begin, title_is_loaded and title_get") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    l.title_state = 6;
    CHECK(ld::title_begin(&l, 5) == 1u);
    CHECK(l.title_state == 0u);
    l.title_loaded = 0;
    CHECK(ld::title_is_loaded(&l, 0) == 0u);
    CHECK(ld::title_get(&l, 0, 0, 0) == 0u);
    CHECK(ld::title_get(&l, 0, 1, 0) == 0u);
    l.title_loaded = 0x00010001;
    CHECK(ld::title_is_loaded(&l, 0) == 0x00010001u);
    CHECK(ld::title_get(&l, 7, 0, 7) == MediaFixture::kLoader + 0x174C);
    CHECK(ld::title_get(&l, 0, 1, 0) == MediaFixture::kLoader + 0x177C);
    CHECK(ld::title_get(&l, 0, 2, 0) == 0u);
    CHECK(ld::title_get(&l, 0, 0xFFFFFFFF, 0) == 0u);
}

TEST_CASE("media: relocate_parts adds the header's address to the parts offset and to each part's three offsets") {
    MediaFixture f;
    const xmem::GuestAddr h = MediaFixture::kFiles;
    f.at<uint8_t>(h + 0) = 0x77;
    f.at<uint8_t>(h + 1) = 2;   // two parts
    f.at<uint32_t>(h + 4) = 0x40;
    const uint32_t offsets[2][4] = {{0xAAAA, 0x10, 0x20, 0x30}, {0xBBBB, 0x100, 0x0, 0xFFFFFFF0}};
    for (int p = 0; p < 2; ++p)
        for (int i = 0; i < 4; ++i) f.at<uint32_t>(h + 0x40 + 16 * p + 4 * i) = offsets[p][i];
    f.at<uint32_t>(h + 0x60 + 4) = 0x1234;   // a third part, past the count: untouched

    ld::relocate_parts(&f.at<ld::PartTableHeader>(h));
    CHECK(f.at<uint8_t>(h) == 0x77);
    CHECK(f.at<uint32_t>(h + 4) == h + 0x40);
    for (int p = 0; p < 2; ++p) {
        CHECK(f.at<uint32_t>(h + 0x40 + 16 * p) == offsets[p][0]);   // the first dword is not an offset
        for (int i = 1; i < 4; ++i) CHECK(f.at<uint32_t>(h + 0x40 + 16 * p + 4 * i) == h + offsets[p][i]);
    }
    CHECK(f.at<uint32_t>(h + 0x64) == 0x1234u);

    // No parts: only the parts offset is relocated.
    const xmem::GuestAddr g = h + 0x1000;
    f.at<uint8_t>(g + 1) = 0;
    f.at<uint32_t>(g + 4) = 0x10;
    f.at<uint32_t>(g + 0x14) = 0x5;
    ld::relocate_parts(&f.at<ld::PartTableHeader>(g));
    CHECK(f.at<uint32_t>(g + 4) == g + 0x10);
    CHECK(f.at<uint32_t>(g + 0x14) == 0x5u);
}

namespace {

// A title .bin file at kFiles, as 0x00038F10 reads it. Every offset is relative to what holds it: the file's section
// entries to the file, an item's data and next offsets to its section. Entries and items are chained by their next
// offsets, which the test lays out of order so that following the chain is what finds them.
//   file +0x04  the number of sections (3)
//   file +0x10  section 0's entry: {section offset, next entry offset}
//   section +0x04  its number of items; section +0x10  the first item: {data offset, next item offset, size}
struct TitleFile {
    static constexpr xmem::GuestAddr kFile = MediaFixture::kFiles;
    static constexpr xmem::GuestAddr kSection0 = kFile + 0x400;
    static constexpr xmem::GuestAddr kSection1 = kFile + 0x200;
    static constexpr xmem::GuestAddr kSection2 = kFile + 0x800;
};

void item(MediaFixture& f, xmem::GuestAddr section, uint32_t offset, uint32_t data, uint32_t next, uint32_t size) {
    f.at<uint32_t>(section + offset) = data;
    f.at<uint32_t>(section + offset + 4) = next;
    f.at<uint32_t>(section + offset + 8) = size;
}

void write_title_file(MediaFixture& f) {
    using T = TitleFile;
    f.at<uint32_t>(T::kFile + 4) = 3;
    // Section entries: 0 at +0x10, 1 at +0x30, 2 at +0x20.
    f.at<uint32_t>(T::kFile + 0x10) = T::kSection0 - T::kFile;
    f.at<uint32_t>(T::kFile + 0x14) = 0x30;
    f.at<uint32_t>(T::kFile + 0x30) = T::kSection1 - T::kFile;
    f.at<uint32_t>(T::kFile + 0x34) = 0x20;
    f.at<uint32_t>(T::kFile + 0x20) = T::kSection2 - T::kFile;
    f.at<uint32_t>(T::kFile + 0x24) = 0x9999;   // never followed: the count ends the loop
    // Section 0: three items, the second absent (size 0); items at +0x10, +0x40, +0x28.
    f.at<uint32_t>(T::kSection0 + 4) = 3;
    item(f, T::kSection0, 0x10, 0x100, 0x40, 8);
    item(f, T::kSection0, 0x40, 0x180, 0x28, 0);
    item(f, T::kSection0, 0x28, 0x1C0, 0x7777, 1);
    // Section 1: two items, the first a part table that is relocated, the second absent.
    f.at<uint32_t>(T::kSection1 + 4) = 2;
    item(f, T::kSection1, 0x10, 0x80, 0x20, 0x40);
    item(f, T::kSection1, 0x20, 0x90, 0x6666, 0);
    const xmem::GuestAddr parts = T::kSection1 + 0x80;
    f.at<uint8_t>(parts + 1) = 1;
    f.at<uint32_t>(parts + 4) = 0x10;
    f.at<uint32_t>(parts + 0x14) = 0x4;
    // Section 2 is not read.
    f.at<uint32_t>(T::kSection2 + 4) = 5;
}

}  // namespace

TEST_CASE("media: title_parse gathers section 0's and section 1's items, relocating section 1's") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    using T = TitleFile;
    write_title_file(f);
    ld::title_parse(&l, T::kFile);

    CHECK(l.title_section0_count == 3u);
    REQUIRE(l.title_section0 != 0u);
    CHECK(game::crt::msize(l.title_section0) == 16u);   // malloc(12), which _heap_alloc rounds to 16
    CHECK(f.at<uint32_t>(l.title_section0) == T::kSection0 + 0x100);
    CHECK(f.at<uint32_t>(l.title_section0 + 4) == 0u);
    CHECK(f.at<uint32_t>(l.title_section0 + 8) == T::kSection0 + 0x1C0);

    CHECK(l.title_section1_count == 2u);
    REQUIRE(l.title_section1 != 0u);
    const xmem::GuestAddr parts = T::kSection1 + 0x80;
    CHECK(f.at<uint32_t>(l.title_section1) == parts);
    CHECK(f.at<uint32_t>(l.title_section1 + 4) == 0u);
    CHECK(f.at<uint32_t>(parts + 4) == parts + 0x10);     // relocated
    CHECK(f.at<uint32_t>(parts + 0x14) == parts + 0x4);
    CHECK(f.at<uint32_t>(T::kSection2 + 4) == 5u);
}

TEST_CASE("media: title_parse stores null arrays for empty sections, and reads nothing from a file of no sections") {
    MediaFixture f;
    ld::Loader& l = f.loader();
    using T = TitleFile;
    write_title_file(f);
    f.at<uint32_t>(T::kSection0 + 4) = 0;
    f.at<uint32_t>(T::kSection1 + 4) = 0;
    l.title_section0 = 0x1234;
    l.title_section1 = 0x5678;
    ld::title_parse(&l, T::kFile);
    CHECK(l.title_section0 == 0u);
    CHECK(l.title_section0_count == 0u);
    CHECK(l.title_section1 == 0u);
    CHECK(l.title_section1_count == 0u);
    CHECK(f.heap_empty());

    f.at<uint32_t>(T::kFile + 4) = 0;
    l.title_section0 = 0x1234;
    l.title_section0_count = 9;
    ld::title_parse(&l, T::kFile);
    CHECK(l.title_section0 == 0x1234u);
    CHECK(l.title_section0_count == 9u);

    // One section: only section 0 is read.
    write_title_file(f);
    f.at<uint32_t>(T::kFile + 4) = 1;
    l.title_section1 = 0x5678;
    l.title_section1_count = 4;
    ld::title_parse(&l, T::kFile);
    CHECK(l.title_section0_count == 3u);
    CHECK(l.title_section1 == 0x5678u);
    CHECK(l.title_section1_count == 4u);
}
