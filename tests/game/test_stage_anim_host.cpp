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

namespace {

constexpr xmem::GuestAddr kGroup0 = StageFixture::kObjects + 0x5000;

struct NavFixture : HostFixture {
    NavFixture() { host()->groups[0] = kGroup0; host()->groups[1] = kGroup1; }
    // Record n: flag at +8 and the four links.
    void record(uint32_t n, uint32_t flag, uint32_t l10, uint32_t l14, uint32_t l18, uint32_t l1c) {
        at<uint32_t>(kGroup0 + n * 0x20 + 8) = flag;
        at<uint32_t>(kGroup0 + n * 0x20 + 0x10) = l10;
        at<uint32_t>(kGroup0 + n * 0x20 + 0x14) = l14;
        at<uint32_t>(kGroup0 + n * 0x20 + 0x18) = l18;
        at<uint32_t>(kGroup0 + n * 0x20 + 0x1C) = l1c;
    }
    uint32_t& header(uint32_t offset) { return at<uint32_t>(kHeader + offset); }
};

}  // namespace

TEST_CASE("stage anim host cursor: mode 0 follows the +0x18 or +0x1C links to the next record that can be selected") {
    NavFixture f;
    f.host()->mode = 0;
    // A ring of four: previous = +0x18, next = +0x1C. Record 1 cannot be selected.
    f.record(0, 1, 0, 0, 3, 1);
    f.record(1, 0, 0, 0, 0, 2);
    f.record(2, 1, 0, 0, 1, 3);
    f.record(3, 1, 0, 0, 2, 0);
    f.header(8) = 0;
    st::select_previous(f.host());
    CHECK(f.header(8) == 3);
    st::select_previous(f.host());
    CHECK(f.header(8) == 2);
    st::select_previous(f.host());   // 2 -> 1 (not selectable) -> 0
    CHECK(f.header(8) == 0);
    st::select_next(f.host());       // 0 -> 1 (not selectable) -> 2
    CHECK(f.header(8) == 2);
    st::select_next(f.host());
    CHECK(f.header(8) == 3);
    st::select_next(f.host());
    CHECK(f.header(8) == 0);
}

TEST_CASE("stage anim host cursor: when the first axis leads back to the cursor, the other axis is tried") {
    NavFixture f;
    f.host()->mode = 0;
    // Record 0 is the only one selectable on the +0x18 axis; its other axis (+0x14 links) leads from record 2 to 5.
    f.record(0, 1, 0, 0, 3, 0);
    f.record(1, 0, 0, 0, 0, 0);
    f.record(2, 0, 0, 5, 1, 0);
    f.record(3, 0, 0, 0, 2, 0);
    f.record(5, 1, 0, 0, 0, 0);
    f.header(8) = 0;
    st::select_previous(f.host());   // 3 -> 2 -> 1 -> 0: back at the cursor; the start is record 2 (found == 0)
    CHECK(f.header(8) == 5);
    // The same with a candidate that cannot be selected and whose link is the stop value: no move.
    f.record(2, 0, 0, 6, 1, 0);
    f.record(6, 0, 0, 6, 0, 0);
    f.header(8) = 0;
    st::select_previous(f.host());
    CHECK(f.header(8) == 0);
    // A chain of unselectable candidates that ends on a selectable one moves there.
    f.record(6, 0, 0, 7, 0, 0);
    f.record(7, 1, 0, 0, 0, 0);
    st::select_previous(f.host());
    CHECK(f.header(8) == 7);
}

TEST_CASE("stage anim host cursor: mode 1 steps through groups[1], skipping the records that cannot be selected") {
    NavFixture f;
    f.host()->mode = 1;
    f.header(0x14) = 4;
    for (uint32_t n = 0; n < 4; ++n) f.at<uint32_t>(kGroup1 + n * 0x20 + 8) = (n == 2) ? 0 : 1;
    f.header(0x18) = 3;
    st::select_previous(f.host());   // 2 is not selectable -> 1
    CHECK(f.header(0x18) == 1);
    st::select_previous(f.host());
    CHECK(f.header(0x18) == 0);
    st::select_previous(f.host());   // wraps to 3
    CHECK(f.header(0x18) == 3);
    st::select_next(f.host());       // wraps to 0
    CHECK(f.header(0x18) == 0);
    st::select_next(f.host());
    CHECK(f.header(0x18) == 1);
    st::select_next(f.host());       // 2 is not selectable -> 3
    CHECK(f.header(0x18) == 3);
}

TEST_CASE("stage anim host cursor: mode 2 counts a column and wraps; other modes do nothing") {
    NavFixture f;
    f.host()->mode = 2;
    f.header(0x24) = 3;
    f.header(0x28) = 1;
    st::step_forward(f.host());
    CHECK(f.header(0x28) == 2);
    st::step_forward(f.host());   // 3 > 3 - 1: back to 0
    CHECK(f.header(0x28) == 0);
    st::step_back(f.host());      // -1 wraps to 3 - 1
    CHECK(f.header(0x28) == 2);
    st::step_back(f.host());
    CHECK(f.header(0x28) == 1);
    f.host()->mode = 5;
    st::step_back(f.host());
    st::step_forward(f.host());
    st::select_next(f.host());
    st::select_previous(f.host());
    CHECK(f.header(0x28) == 1);
    CHECK(f.header(8) == 0);
    CHECK(f.header(0x18) == 0);
}

TEST_CASE("stage anim host cursor: step_back and step_forward in mode 0 use their own links and stop values") {
    NavFixture f;
    f.host()->mode = 0;
    // step_back follows +0x10 links; step_forward follows +0x14 links.
    f.record(0, 1, 2, 3, 0, 0);
    f.record(2, 1, 0, 0, 0, 0);
    f.record(3, 0, 0, 4, 0, 0);
    f.record(4, 1, 0, 0, 0, 0);
    f.header(8) = 0;
    st::step_back(f.host());
    CHECK(f.header(8) == 2);
    f.header(8) = 0;
    st::step_forward(f.host());   // 0 -> 3 (not selectable) -> 4
    CHECK(f.header(8) == 4);
}
