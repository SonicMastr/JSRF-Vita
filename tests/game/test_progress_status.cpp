// The progress object's set_status_bit (0x00039CB0, game/src/progress/status.cpp): a status bit and the task manager's
// game value that mirrors it, on the progress fixture with a task manager of the test's own.
#include <doctest/doctest.h>

#include <cstdint>

#include "progress/progress.h"
#include "progress_fixture.h"
#include "task/task.h"

namespace pg = game::progress;
using test_support::ProgressFixture;

namespace {

// A task manager inside the fixture's memory: only its game values (+0x7868) are touched, and the slots of status bits
// 0-31 (0x151-0x170) lie at +0x7DAC-+0x7E2B.
constexpr xmem::GuestAddr kManager = 0x00232000;

uint32_t& game_value(ProgressFixture& f, uint32_t index) {
    return f.at<uint32_t>(kManager + 0x7868 + 4 * index);
}

}  // namespace

TEST_CASE("progress: set_status_bit sets the bit and the game value 0x151 + bit to -1, and returns -1") {
    ProgressFixture f;
    f.at<uint32_t>(game::task::kManagerPointer) = kManager;
    f.progress().status_bits = 0x00000046u;
    game_value(f, 0x151 + 4) = 7;
    game_value(f, 0x151 + 5) = 9;
    CHECK(pg::set_status_bit(f.self(), 4) == 0xFFFFFFFFu);
    CHECK(f.progress().status_bits == 0x00000056u);
    CHECK(game_value(f, 0x151 + 4) == 0xFFFFFFFFu);
    CHECK(game_value(f, 0x151 + 5) == 9u);   // the next value is left alone
    CHECK(game_value(f, 0x151 + 3) == 0u);
    CHECK(pg::set_status_bit(f.self(), 31) == 0xFFFFFFFFu);
    CHECK(f.progress().status_bits == 0x80000056u);
    CHECK(game_value(f, 0x170) == 0xFFFFFFFFu);
    CHECK(pg::set_status_bit(f.self(), 1) == 0xFFFFFFFFu);   // already set: the value is still written
    CHECK(f.progress().status_bits == 0x80000056u);
    CHECK(game_value(f, 0x152) == 0xFFFFFFFFu);
}

TEST_CASE("progress: set_status_bit of bit 32 or more does nothing and returns the object's address") {
    ProgressFixture f;
    f.at<uint32_t>(game::task::kManagerPointer) = kManager;
    f.progress().status_bits = 0x00000046u;
    CHECK(pg::set_status_bit(f.self(), 32) == pg::kProgress);   // not bit 0 of a wrapped shift
    CHECK(pg::set_status_bit(f.self(), 0xFFFFFFFFu) == pg::kProgress);   // unsigned: JAE
    CHECK(f.progress().status_bits == 0x00000046u);
    CHECK(game_value(f, 0x151 + 32) == 0u);
    CHECK(game_value(f, 0x151) == 0u);
}
