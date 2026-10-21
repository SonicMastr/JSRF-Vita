// The animated channels (game/src/stage/keyframes.cpp): the choice of a channel's animation, the blend of its keys at
// the channel's time, its advance and reset, and the update that gives the device a rectangle record (one virtual call
// with an out-parameter buffer, recorded by the fixture).
#include <doctest/doctest.h>

#include <cstdint>
#include <vector>

#include "stage/keyframes.h"
#include "stage_fixture.h"

namespace st = game::stage;
using test_support::RecordedCall;
using test_support::StageFixture;

namespace {

constexpr xmem::GuestAddr kChannels = StageFixture::kObjects;
constexpr xmem::GuestAddr kAnimation0 = StageFixture::kObjects + 0x100;
constexpr xmem::GuestAddr kAnimation1 = StageFixture::kObjects + 0x140;
constexpr xmem::GuestAddr kKeysA = StageFixture::kObjects + 0x200;
constexpr xmem::GuestAddr kKeysB = StageFixture::kObjects + 0x300;
constexpr xmem::GuestAddr kProgressOptionC = 0x001EFFB0 + 0x2980;
constexpr xmem::GuestAddr kTarget = StageFixture::kObjects + 0x400;
constexpr xmem::GuestAddr kTargetVtable = StageFixture::kObjects + 0x500;

struct KeyFixture : StageFixture {
    st::KeyframeChannels* channels() { return xmem::host<st::KeyframeChannels>(kChannels); }
    void keys(xmem::GuestAddr at, const std::vector<std::pair<uint16_t, uint16_t>>& entries) {
        for (size_t i = 0; i < entries.size(); ++i) {
            this->at<uint16_t>(at + i * 4) = entries[i].first;
            this->at<uint16_t>(at + i * 4 + 2) = entries[i].second;
        }
    }
    void animation(xmem::GuestAddr at, uint32_t frames, xmem::GuestAddr a, xmem::GuestAddr b) {
        this->at<uint32_t>(at) = frames;
        this->at<uint32_t>(at + 4) = a;
        this->at<uint32_t>(at + 8) = b;
    }
};

}  // namespace

TEST_CASE("stage channel animation: needs the progress object's option C; 3 takes the pointer argument, else the table") {
    KeyFixture f;
    f.at<uint32_t>(st::kAnimationTable + 4 * 2) = 0xA2;
    f.at<uint32_t>(st::kDefaultChannel) = 3;
    f.channels()->time[1] = 5.0f;
    // Option C clear: nothing happens.
    st::set_channel_animation(f.channels(), 1, 2, 0);
    CHECK(f.channels()->animation[1] == 0);
    CHECK(f.channels()->time[1] == 5.0f);
    f.at<uint32_t>(kProgressOptionC) = 1;
    st::set_channel_animation(f.channels(), 1, 2, 0x99);   // from the table
    CHECK(f.channels()->animation[1] == 0xA2);
    CHECK(f.channels()->time[1] == 0.0f);
    f.channels()->time[0] = 7.0f;
    st::set_channel_animation(f.channels(), 0, 3, 0x1234);   // the pointer argument itself
    CHECK(f.channels()->animation[0] == 0x1234);
    CHECK(f.channels()->time[0] == 0.0f);
    f.channels()->time[3] = 7.0f;
    st::set_channel_animation(f.channels(), 4, 3, 0x4321);   // channel 4 is the one at *(0x00251F20)
    CHECK(f.channels()->animation[3] == 0x4321);
    CHECK(f.channels()->time[3] == 0.0f);
}

TEST_CASE("stage channel values: the keys around the time are blended and truncated, one list in each half") {
    KeyFixture f;
    f.animation(kAnimation0, 100, kKeysA, kKeysB);
    f.channels()->animation[0] = kAnimation0;
    // List A: (0, 100), (10, 200), (20, 0). List B: (0, 100), (8, 101), (16, 1000).
    f.keys(kKeysA, {{0, 100}, {10, 200}, {20, 0}});
    f.keys(kKeysB, {{0, 100}, {8, 101}, {16, 1000}});
    f.channels()->time[0] = 2.5f;
    // A: f = 0.25: 0.75 * 100 + 200 * 0.25 = 125. B: 2.5 / 8 = 0.3125: 0.6875 * 100 + 101 * 0.3125 = 100.3125 -> 100.
    CHECK(st::channel_values(f.channels(), 0) == ((125u << 16) | 100u));
    // Past the first segment: the walk goes on to the segment that holds the time.
    f.channels()->time[0] = 15.0f;
    // A between (10, 200) and (20, 0): f = 0.5 -> 100. B between (8, 101) and (16, 1000): 7 / 8 = 0.875:
    // 0.125 * 101 + 1000 * 0.875 = 887.5 -> 887.
    CHECK(st::channel_values(f.channels(), 0) == ((100u << 16) | 887u));
    // A missing list gives 0 in its half.
    f.animation(kAnimation0, 100, 0, kKeysB);
    CHECK(st::channel_values(f.channels(), 0) == 887u);
    f.animation(kAnimation0, 100, kKeysA, 0);
    CHECK(st::channel_values(f.channels(), 0) == (100u << 16));
}

TEST_CASE("stage channel values: values up to 16 bits fill each half") {
    KeyFixture f;
    f.animation(kAnimation0, 100, kKeysA, kKeysB);
    f.channels()->animation[0] = kAnimation0;
    // (0, 0) -> (4, 0xFFFF) at 3 is 0xBFFF (49151.25); (0, 0xFFFF) -> (8, 0xFFFF) at 3 is 0xFFFF (65535.0 exactly).
    f.keys(kKeysA, {{0, 0}, {4, 0xFFFF}, {8, 0xFFFF}});
    f.keys(kKeysB, {{0, 0xFFFF}, {8, 0xFFFF}, {16, 0xFFFF}});
    f.channels()->time[0] = 3.0f;
    CHECK(st::channel_values(f.channels(), 0) == ((0xBFFFu << 16) | 0xFFFFu));
}

TEST_CASE("stage channel advance: the time goes up by one as a float; at the last frame the animation is dropped") {
    KeyFixture f;
    f.animation(kAnimation0, 5, 0, 0);
    f.channels()->animation[2] = kAnimation0;
    f.channels()->time[2] = 1.5f;
    st::advance_channel(f.channels(), 2);
    CHECK(f.channels()->time[2] == 2.5f);
    CHECK(f.channels()->animation[2] == kAnimation0);
    f.channels()->time[2] = 2.5f;
    st::advance_channel(f.channels(), 2);   // 3.5 < 5 - 1
    CHECK(f.channels()->time[2] == 3.5f);
    CHECK(f.channels()->animation[2] == kAnimation0);
    st::advance_channel(f.channels(), 2);   // 4.5 >= 4: reset
    CHECK(f.channels()->time[2] == 0.0f);
    CHECK(f.channels()->animation[2] == 0);
}

TEST_CASE("stage channel advance: the frame count is read as unsigned, so a negative one is huge") {
    KeyFixture f;
    f.animation(kAnimation0, 0xFFFFFFF0u, 0, 0);   // 4294967280 frames
    f.channels()->animation[0] = kAnimation0;
    f.channels()->time[0] = 1000.0f;
    st::advance_channel(f.channels(), 0);
    CHECK(f.channels()->time[0] == 1001.0f);
    CHECK(f.channels()->animation[0] == kAnimation0);
    f.animation(kAnimation0, 0, 0, 0);   // no frames: -1 <= any time
    st::advance_channel(f.channels(), 0);
    CHECK(f.channels()->animation[0] == 0);
}

TEST_CASE("stage channel update: a changed pair of values is given to slot 0x50 of the target, then the channel advances") {
    KeyFixture f;
    f.animation(kAnimation0, 100, kKeysA, kKeysB);
    f.channels()->animation[1] = kAnimation0;
    f.keys(kKeysA, {{0, 100}, {10, 200}, {20, 0}});
    f.keys(kKeysB, {{0, 100}, {8, 101}, {16, 1000}});
    f.channels()->time[1] = 2.5f;
    f.at<uint32_t>(kTarget) = kTargetVtable;
    f.at<uint32_t>(kTargetVtable + 0x50) = 0x00F00050;
    std::vector<uint32_t> record;
    f.on_call = [&](const RecordedCall& c) {
        for (uint32_t i = 0; i < 6; ++i) record.push_back(f.at<uint32_t>(c.args[2] + i * 4));
        return 0u;
    };
    st::update_channel(f.channels(), 1, 0x77, kTarget);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == 0x00F00050);
    CHECK(f.calls[0].convention == game::guest::Convention::Stdcall);
    CHECK(f.calls[0].args[0] == kTarget);
    CHECK(f.calls[0].args[1] == 0x001E1874);
    CHECK(record == std::vector<uint32_t>{0x18, 0x10, 0x77, 0, 125, 100});
    CHECK(f.channels()->last[1] == ((125u << 16) | 100u));
    CHECK(f.channels()->time[1] == 3.5f);
    // The same values again: no call, but the channel still advances.
    f.channels()->time[1] = 2.5f;
    f.calls.clear();
    st::update_channel(f.channels(), 1, 0x77, kTarget);
    CHECK(f.calls.empty());
    CHECK(f.channels()->time[1] == 3.5f);
}

TEST_CASE("stage channel update: without an animation, a remembered pair is cleared with a record of zeros") {
    KeyFixture f;
    f.at<uint32_t>(kTarget) = kTargetVtable;
    f.at<uint32_t>(kTargetVtable + 0x50) = 0x00F00050;
    f.channels()->last[2] = 0x12345678;
    std::vector<uint32_t> record;
    f.on_call = [&](const RecordedCall& c) {
        for (uint32_t i = 0; i < 6; ++i) record.push_back(f.at<uint32_t>(c.args[2] + i * 4));
        return 0u;
    };
    st::update_channel(f.channels(), 2, 0x55, kTarget);
    REQUIRE(f.calls.size() == 1);
    CHECK(record == std::vector<uint32_t>{0x18, 0x10, 0x55, 0, 0, 0});
    CHECK(f.channels()->last[2] == 0);
    // Nothing remembered: nothing to do.
    f.calls.clear();
    st::update_channel(f.channels(), 2, 0x55, kTarget);
    CHECK(f.calls.empty());
}
