// The progress object's spots (spec M12 §3, game/src/progress/spots.cpp): three 256-bit sets (open, done, done
// recently), their counts, and the count of a stage's spots from the table at 0x001F8C38.
#include <doctest/doctest.h>

#include <cstdint>

#include "progress_fixture.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

TEST_CASE("progress: open_spot and spot_is_open use the 256-bit set at +0xD8; spot 256 or more is ignored") {
    ProgressFixture f;
    pg::open_spot(f.self(), 0);
    pg::open_spot(f.self(), 69);    // dword 2, bit 5
    pg::open_spot(f.self(), 255);
    CHECK(f.progress().spots_open[0] == 1u);
    CHECK(f.progress().spots_open[2] == 1u << 5);
    CHECK(f.progress().spots_open[7] == 0x80000000u);
    pg::open_spot(f.self(), 256);   // would be the done set's bit 0 if unchecked
    CHECK(f.progress().spots_done[0] == 0u);
    CHECK(pg::spot_is_open(f.self(), 69) == 1u);
    CHECK(pg::spot_is_open(f.self(), 68) == 0u);
    CHECK(pg::spot_is_open(f.self(), 255) == 1u);
    f.progress().spots_done[0] = 1;
    CHECK(pg::spot_is_open(f.self(), 256) == 0u);
}

TEST_CASE("progress: mark_spot_done sets the spot in the done and recently-done sets") {
    ProgressFixture f;
    pg::mark_spot_done(f.self(), 40);
    CHECK(f.progress().spots_done[1] == 1u << 8);
    CHECK(f.progress().spots_done_recently[1] == 1u << 8);
    CHECK(f.progress().spots_open[1] == 0u);
    pg::mark_spot_done(f.self(), 256);
    CHECK(f.progress().stage_bits[0] == 0u);   // the word after the recently-done set
    CHECK(pg::spot_done_recently(f.self(), 40) == 1u);
    CHECK(pg::spot_done_recently(f.self(), 41) == 0u);
    CHECK(pg::spot_done_recently(f.self(), 256) == 0u);
}

TEST_CASE("progress: spot_open_not_done is open and not done") {
    ProgressFixture f;
    pg::open_spot(f.self(), 10);
    pg::open_spot(f.self(), 11);
    pg::mark_spot_done(f.self(), 11);
    pg::mark_spot_done(f.self(), 12);
    CHECK(pg::spot_open_not_done(f.self(), 10) == 1u);
    CHECK(pg::spot_open_not_done(f.self(), 11) == 0u);
    CHECK(pg::spot_open_not_done(f.self(), 12) == 0u);
    CHECK(pg::spot_open_not_done(f.self(), 13) == 0u);
    f.progress().stage_bits[0] = 0xFFFFFFFFu;   // what an unchecked spot 256 would read as open
    CHECK(pg::spot_open_not_done(f.self(), 256) == 0u);
}

TEST_CASE("progress: the recently-done set is cleared, refilled from the done set and counted") {
    ProgressFixture f;
    for (uint32_t i = 0; i < 8; ++i) {
        f.progress().spots_done[i] = 0x01010101u << i;   // four bits per dword
        f.progress().spots_done_recently[i] = 0xFFFFFFFFu;
    }
    f.progress().stage_bits[0] = 0xFFFFFFFFu;
    CHECK(pg::count_recent_spots(f.self()) == 256u);
    pg::clear_recent_spots(f.self());
    CHECK(pg::count_recent_spots(f.self()) == 0u);
    CHECK(f.progress().stage_bits[0] == 0xFFFFFFFFu);
    CHECK(f.progress().spots_done[7] == 0x80808080u);
    pg::copy_done_to_recent_spots(f.self());
    for (uint32_t i = 0; i < 8; ++i) CHECK(f.progress().spots_done_recently[i] == 0x01010101u << i);
    CHECK(pg::count_recent_spots(f.self()) == 32u);
    f.progress().spots_done_recently[3] = 0x80000001u;
    CHECK(pg::count_recent_spots(f.self()) == 30u);
}

TEST_CASE("progress: count_stage_spots counts the spots whose stage number (0x001F8C38) is the stage id's") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(2, 13, 7);   // entry 23
    f.at<uint32_t>(pg::kSpotStages + 0 * 4) = 7;
    f.at<uint32_t>(pg::kSpotStages + 31 * 4) = 7;
    f.at<uint32_t>(pg::kSpotStages + 32 * 4) = 7;
    f.at<uint32_t>(pg::kSpotStages + 255 * 4) = 7;
    f.at<uint32_t>(pg::kSpotStages + 256 * 4) = 7;   // past the table
    f.at<uint32_t>(pg::kSpotStages + 100 * 4) = 8;
    CHECK(pg::count_stage_spots(stage) == 4u);
    CHECK(pg::count_stage_spots(f.stage_id(0, 0, 8)) == 1u);
    // A stage number of 0: every other entry of the zeroed table.
    CHECK(pg::count_stage_spots(f.stage_id(9, 9, 0)) == 251u);
}

TEST_CASE("progress: a stage id's number comes from (major % 10) * 10 + minor % 10") {
    ProgressFixture f;
    f.at<uint32_t>(pg::kStageNumbers + 34 * 4) = 0x55;
    f.at<uint32_t>(pg::kStageNumbers + 55 * 4) = 0x55;
    CHECK(pg::stage_number(3u << 16 | 4) == 0x55u);
    CHECK(pg::stage_number(13u << 16 | 24) == 0x55u);
    CHECK(pg::stage_number(0xFFFFu << 16 | 0xFFFF) == 0x55u);   // unsigned: 65535 % 10 is 5, so entry 55
    f.at<uint32_t>(pg::kStageNumbers + 99 * 4) = 0x66;   // past the 60 entries: the next table's dwords
    CHECK(pg::stage_number(9u << 16 | 9) == 0x66u);
}

TEST_CASE("progress: count_recent_stage_spots counts recently-done spots of the stage") {
    ProgressFixture f;
    const uint32_t stage = f.stage_id(1, 1, 3);
    for (uint32_t spot : {5u, 37u, 38u, 200u, 255u}) f.at<uint32_t>(pg::kSpotStages + spot * 4) = 3;
    pg::mark_spot_done(f.self(), 5);
    pg::mark_spot_done(f.self(), 38);
    pg::mark_spot_done(f.self(), 255);
    pg::mark_spot_done(f.self(), 6);     // another stage
    f.progress().spots_done[6] = 0xFFFFFFFFu;   // done, but not recently: not counted
    CHECK(pg::count_recent_stage_spots(f.self(), stage) == 3u);
    pg::clear_recent_spots(f.self());
    CHECK(pg::count_recent_stage_spots(f.self(), stage) == 0u);
}

TEST_CASE("progress: spot_is_done takes a spot stage and a spot: bit stage * 28 + spot of the done set") {
    ProgressFixture f;
    pg::mark_spot_done(f.self(), 3 * 28 + 5);
    CHECK(pg::spot_is_done(f.self(), 3, 5) == 1u);
    CHECK(pg::spot_is_done(f.self(), 2, 33) == 1u);   // the same bit
    CHECK(pg::spot_is_done(f.self(), 3, 4) == 0u);
    f.progress().spots_done_recently[0] = 1;
    CHECK(pg::spot_is_done(f.self(), 9, 4) == 0u);    // 256: not checked against the next set
    // The index is computed in 32 bits: 0x09249249 * 28 is 0xFFFFFFFC, and + 4 wraps to spot 0.
    CHECK(pg::spot_is_done(f.self(), 0x09249249u, 4) == 0u);
    pg::mark_spot_done(f.self(), 0);
    CHECK(pg::spot_is_done(f.self(), 0x09249249u, 4) == 1u);
}
