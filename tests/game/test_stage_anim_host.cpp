// The animation host (game/src/stage/anim_host.cpp): the header defaults, the group fill, the mark and index lookups,
// the save slots over the progress object, and the deleting destructor (which runs the original 0x00067980 through
// game::guest).
#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "crt/malloc.h"
#include "progress/progress.h"
#include "stage/anim_host.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::StageFixture;
using test_support::StageHeapFixture;

namespace {

constexpr xmem::GuestAddr kHost = StageFixture::kObjects;
constexpr xmem::GuestAddr kHeader = StageFixture::kObjects + 0x1000;
constexpr xmem::GuestAddr kGroup1 = StageFixture::kObjects + 0x2000;
constexpr xmem::GuestAddr kSaves = StageFixture::kObjects + 0x3000;
constexpr xmem::GuestAddr kBuffer0 = StageFixture::kObjects + 0x4000;

struct HostFixture : StageFixture {
    st::AnimHost* host() { return xmem::host<st::AnimHost>(kHost); }
    HostFixture() { host()->header = kHeader; }
};

}  // namespace

TEST_CASE("stage anim host: the header's first 0x30 bytes are zeroed and given their defaults") {
    HostFixture f;
    for (uint32_t i = 0; i < 0x40; i += 4) f.at<uint32_t>(kHeader + i) = 0xDDDDDDDDu;
    st::reset_header(f.host());
    const uint32_t want[12] = {0, 9, 0, 0xFFFFFFFFu, 1, 3, 0, 0, 2, 2, 0, 1};
    for (uint32_t i = 0; i < 12; ++i) CHECK_MESSAGE(f.at<uint32_t>(kHeader + i * 4) == want[i], "dword ", i);
    CHECK(f.at<uint32_t>(kHeader + 0x30) == 0xDDDDDDDDu);   // past the record
}

TEST_CASE("stage anim host: fill_group mode 1 numbers the records, mode 0 copies the entries' markers") {
    HostFixture f;
    f.host()->groups[1] = kGroup1;
    f.at<uint32_t>(kHeader + 0x14) = 3;
    for (uint32_t i = 0; i < 0x80; i += 4) f.at<uint32_t>(kGroup1 + i) = 0xEEEEEEEEu;
    st::fill_group(f.host(), 1);
    for (uint32_t i = 0; i < 3; ++i) {
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 0) == i);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 4) == 2);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 8) == 1);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 0xC) == 0);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 0x10) == 0);   // cleared
    }
    CHECK(f.at<uint32_t>(kGroup1 + 3 * 0x20) == 0xEEEEEEEEu);   // beyond the count

    // Mode 0: the entries at saves + 0x1C + 0x10 * i give the markers. With flags 0 every record gets 1 at +8.
    f.host()->saves = kSaves;
    f.at<uint32_t>(kSaves + 0x1C) = 1;
    f.at<uint32_t>(kSaves + 0x2C) = 0;
    f.at<uint32_t>(kSaves + 0x3C) = 5;
    st::fill_group(f.host(), 0);
    for (uint32_t i = 0; i < 3; ++i) {
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 0) == i);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 4) == 2);
        CHECK(f.at<uint32_t>(kGroup1 + i * 0x20 + 8) == 1);
    }
    CHECK(f.at<uint32_t>(kGroup1 + 0xC) == 1);
    CHECK(f.at<uint32_t>(kGroup1 + 0x2C) == 0);
    CHECK(f.at<uint32_t>(kGroup1 + 0x4C) == 5);
    // With flags set, only the records whose marker is 1 get the 1.
    f.host()->flags = 1;
    st::fill_group(f.host(), 0);
    CHECK(f.at<uint32_t>(kGroup1 + 0x08) == 1);
    CHECK(f.at<uint32_t>(kGroup1 + 0x28) == 0);
    CHECK(f.at<uint32_t>(kGroup1 + 0x48) == 0);
    // Another mode only clears; no group or no saves is as the original leaves it.
    st::fill_group(f.host(), 2);
    CHECK(f.at<uint32_t>(kGroup1 + 4) == 0);
    f.at<uint32_t>(kGroup1 + 4) = 0x42;
    f.host()->saves = 0;
    st::fill_group(f.host(), 0);   // cleared, then nothing to read
    CHECK(f.at<uint32_t>(kGroup1 + 4) == 0);
    f.at<uint32_t>(kGroup1 + 4) = 0x42;
    f.host()->groups[1] = 0;
    st::fill_group(f.host(), 1);
    CHECK(f.at<uint32_t>(kGroup1 + 4) == 0x42);
}

TEST_CASE("stage anim host: the index table maps an index to a record number, and a record's address") {
    HostFixture f;
    f.at<uint32_t>(st::kAnimIndexTable + 4 * 3) = 7;
    CHECK(st::index_table_value(3) == 7);
    CHECK(st::record_address(f.host(), 3) == kHost + 0x34C + 7 * 0x50);
}

TEST_CASE("stage anim host: marks come from the first save entry or are cleared") {
    HostFixture f;
    f.host()->saves = kSaves;
    f.at<uint32_t>(kSaves + 0x1C) = 11;
    f.at<uint32_t>(kSaves + 0x2C) = 22;
    f.at<uint32_t>(kSaves + 0x3C) = 33;
    st::set_marks(f.host(), 0);
    CHECK(f.at<uint32_t>(kHost + 0x688) == 11);
    CHECK(f.at<uint32_t>(kHost + 0x698) == 22);
    CHECK(f.at<uint32_t>(kHost + 0x6A8) == 33);
    st::set_marks(f.host(), 2);   // neither mode: nothing changes
    CHECK(f.at<uint32_t>(kHost + 0x688) == 11);
    st::set_marks(f.host(), 1);
    CHECK(f.at<uint32_t>(kHost + 0x688) == 0);
    CHECK(f.at<uint32_t>(kHost + 0x698) == 0);
    CHECK(f.at<uint32_t>(kHost + 0x6A8) == 0);
    CHECK(f.at<uint32_t>(kHost + 0x68C) == 0);   // only the first dword of each row
}

TEST_CASE("stage anim host: header and group lookups, and the first save marker") {
    HostFixture f;
    f.at<uint32_t>(kHeader + 0x08) = 100;
    f.at<uint32_t>(kHeader + 0x18) = 101;
    CHECK(st::header_field(f.host(), 0) == 100);
    CHECK(st::header_field(f.host(), 1) == 101);
    CHECK(st::group_field(f.host(), 2, 5) == 0);   // group 2 is not allocated
    f.host()->groups[2] = kGroup1;
    f.at<uint32_t>(kGroup1 + 5 * 0x20 + 8) = 0x55;
    CHECK(st::group_field(f.host(), 2, 5) == 0x55);
    CHECK(st::first_save_marker(f.host()) == 0);
    f.host()->saves = kSaves;
    CHECK(st::first_save_marker(f.host()) == kSaves + 0x1C);
}

TEST_CASE("stage anim host: a save slot is written through the progress object and described in the entries") {
    HostFixture f;
    f.host()->saves = kSaves;
    f.host()->save_buffers[1] = kBuffer0;
    game::progress::Progress& progress = game::global<game::progress::Progress>(game::progress::kProgress);
    progress.counter = 123;
    progress.frame_count = 60 * 77;
    CHECK(st::write_save_slot(f.host(), 1) == 1);
    CHECK(f.at<uint32_t>(kSaves + 0x10 + 0x1C) == 1);
    CHECK(f.at<uint32_t>(kSaves + 0x30) == 123);          // entry index + 2, first dword
    CHECK(f.at<uint32_t>(kSaves + 0x10 + 0x24) == 77);    // seconds
    // The buffer holds a save file that the progress object accepts back (load_save returns 0 for the same bit counts).
    CHECK(st::load_save_slot(f.host(), 1) == 0);
}

TEST_CASE("stage anim host: the destructor runs the original 0x00067980, then frees the host when bit 0 is set") {
    StageHeapFixture f;
    const xmem::GuestAddr h = game::crt::malloc(0x700);
    st::AnimHost* host = xmem::host<st::AnimHost>(h);
    CHECK(st::destroy_anim_host(host, 2) == host);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == st::kAnimHostDestructor);
    CHECK(f.calls[0].convention == game::guest::Convention::Thiscall);
    CHECK(f.calls[0].ecx == h);
    CHECK(game::crt::malloc(0x700) != h);
    CHECK(st::destroy_anim_host(host, 1) == host);
    CHECK(f.calls.size() == 2);
    CHECK(game::crt::malloc(0x700) == h);
}
