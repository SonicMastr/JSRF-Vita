// The draw-tick hook at 0x0015FA20 (spec M16-D12): the game's RDTSC, called once per pacing-mode-0 tick right after
// the update (0x00013B33). It hands the tick to an observer and, with --skip-draw-every, leaves chosen ticks
// unpresented through game+0x74. The game object and the pointer to it are a buffer here.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "pacing/draw_tick.h"

using host::pacing::DrawTickConfig;
using host::pacing::DrawTickServices;

namespace {

// The buffer holds the game-object pointer 0x0022FCE0 at offset 0 and the 0x8840-byte game object from offset 0x100.
constexpr uint32_t kGame = 0x00400000;   // where the fake game object lives
constexpr uint32_t kObjectOffset = 0x100;
std::vector<uint8_t> g_memory(kObjectOffset + 0x8840);
int g_waits = 0;
std::vector<uint32_t> g_observed;

uint32_t* dword_at(uint32_t address) {
    if (address == host::pacing::kGameObjectPointer) return reinterpret_cast<uint32_t*>(&g_memory[0]);
    REQUIRE((address >= kGame && address + 4 <= kGame + 0x8840));
    return reinterpret_cast<uint32_t*>(&g_memory[kObjectOffset + (address - kGame)]);
}

uint64_t fake_timestamp() {
    return 0x0123456789ABCDEFull;
}
void XBOXAPI fake_wait() {
    ++g_waits;
}

DrawTickServices fake_services() {
    DrawTickServices s;
    s.dword_at = &dword_at;
    s.timestamp = &fake_timestamp;
    s.wait_for_next_field = &fake_wait;
    return s;
}

uint32_t& game_dword(uint32_t offset) {
    return *dword_at(kGame + offset);
}

void reset_game(uint32_t tick, uint32_t skip_present) {
    std::fill(g_memory.begin(), g_memory.end(), uint8_t(0));
    *dword_at(host::pacing::kGameObjectPointer) = kGame;
    game_dword(host::pacing::kGameTickOffset) = tick;
    game_dword(host::pacing::kSkipPresentOffset) = skip_present;
    g_waits = 0;
    g_observed.clear();
}

}  // namespace

TEST_CASE("draw tick hook: returns a timestamp as the original RDTSC does and leaves the game alone when idle") {
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
    reset_game(5, 0);
    CHECK(host::pacing::draw_tick_point() == 0x0123456789ABCDEFull);
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    CHECK(g_waits == 0);
}

TEST_CASE("draw tick hook: the fixed pattern skips every n-th tick and waits a field in place of Present") {
    DrawTickConfig config;
    config.skip_every = 2;
    config.on_tick = [](uint32_t tick) { g_observed.push_back(tick); };
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(4, 0);
    host::pacing::draw_tick_point();   // tick 4: drawn
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    CHECK(g_waits == 0);
    game_dword(host::pacing::kGameTickOffset) = 5;
    host::pacing::draw_tick_point();   // tick 5: skipped
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 1);
    CHECK(g_waits == 1);
    CHECK(g_observed == std::vector<uint32_t>{4, 5});
}

TEST_CASE("draw tick hook: a tick the game already leaves unpresented is not touched") {
    DrawTickConfig config;
    config.skip_every = 3;
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(8, 2);   // 8 % 3 == 2: chosen, but the game set game+0x74 itself (any non-zero value)
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 2);
    CHECK(g_waits == 0);   // no Present to stand in for: the game skips this one itself
}

TEST_CASE("draw tick hook: the observer sees the tick before anything is skipped") {
    DrawTickConfig config;
    config.skip_every = 2;
    config.on_tick = [](uint32_t tick) {
        g_observed.push_back(tick);
        CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    };
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(7, 0);
    host::pacing::draw_tick_point();
    CHECK(g_observed == std::vector<uint32_t>{7});
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 1);
}

TEST_CASE("draw tick hook: draw_tick_config takes --skip-draw-every and is inactive without the options") {
    host::Options o;
    CHECK_FALSE(host::pacing::draw_tick_config(o).active());
    o.skip_draw_every = 2;
    CHECK(host::pacing::draw_tick_config(o).active());
    CHECK(host::pacing::draw_tick_config(o).skip_every == 2u);
    const host::Options observed;
    CHECK(host::pacing::draw_tick_config(observed, [](uint32_t) {}).active());
}
