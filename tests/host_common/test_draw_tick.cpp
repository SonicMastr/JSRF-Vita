// The draw-tick hook at 0x0015FA20 (spec M16-D12): the game's RDTSC, called once per pacing-mode-0 tick right after
// the update (0x00013B33). It hands the tick to an observer, with --skip-draw-every leaves chosen ticks unpresented
// through game+0x74, and with --catch-up leaves the ticks unpresented that the catch-up policy asks for. The game object and the pointer to it are a buffer here.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

#include "pacing/draw_tick.h"
#include "pacing/phase_timers.h"

using host::pacing::DrawTickConfig;
using host::pacing::DrawTickServices;

namespace {

// The buffer holds the game-object pointer 0x0022FCE0 at offset 0 and the 0x8840-byte game object from offset 0x100.
constexpr uint32_t kGame = 0x00400000;   // where the fake game object lives
constexpr uint32_t kObjectOffset = 0x100;
std::vector<uint8_t> g_memory(kObjectOffset + 0x8840);
int g_waits = 0;
std::vector<uint32_t> g_observed;
uint64_t g_clock_ns = 0;   // what the hook's injected monotonic clock reads (the catch-up policy's time)

uint32_t* dword_at(uint32_t address) {
    if (address == host::pacing::kGameObjectPointer) return reinterpret_cast<uint32_t*>(&g_memory[0]);
    REQUIRE((address >= kGame && address + 4 <= kGame + 0x8840));
    return reinterpret_cast<uint32_t*>(&g_memory[kObjectOffset + (address - kGame)]);
}

uint64_t fake_timestamp() {
    return 0x0123456789ABCDEFull;
}
uint64_t fake_monotonic_ns() {
    return g_clock_ns;
}
void XBOXAPI fake_wait() {
    ++g_waits;
}

DrawTickServices fake_services() {
    DrawTickServices s;
    s.dword_at = &dword_at;
    s.timestamp = &fake_timestamp;
    s.monotonic_ns = &fake_monotonic_ns;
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
    g_clock_ns = 0;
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

namespace {
constexpr uint64_t kMs = 1'000'000;
}

TEST_CASE("draw tick hook: catch-up sets game+0x74 for a lagging tick and never waits for a field") {
    DrawTickConfig config;
    config.catch_up_ticks = 3;
    CHECK(config.active());
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(10, 0);
    g_clock_ns = 5'000 * kMs;
    host::pacing::draw_tick_point();   // the first tick anchors the policy: shown
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    g_clock_ns += 40 * kMs;            // 40 ms later: 23 ms behind the fixed 59.94 Hz tick rate
    game_dword(host::pacing::kGameTickOffset) = 11;
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 1);
    CHECK(g_waits == 0);   // unlike --skip-draw-every: catch-up exists to run the next update at once
}

TEST_CASE("draw tick hook: catch-up leaves the game's own unpresented flag alone and a tick on time presented") {
    DrawTickConfig config;
    config.catch_up_ticks = 2;
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(0, 0);
    g_clock_ns = 1'000 * kMs;
    host::pacing::draw_tick_point();
    g_clock_ns += 17 * kMs;   // on time: 0.3 ms over one period is not a period behind
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    game_dword(host::pacing::kSkipPresentOffset) = 2;   // the game's own (any non-zero value)
    g_clock_ns += 60 * kMs;
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 2);
    CHECK(g_waits == 0);
}

TEST_CASE("draw tick hook: with catch-up 1 the clock is never needed and nothing is skipped") {
    DrawTickConfig config;
    config.on_tick = [](uint32_t) {};
    DrawTickServices services = fake_services();
    services.monotonic_ns = nullptr;
    host::pacing::set_draw_tick(services, config);
    reset_game(0, 0);
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
}

TEST_CASE("draw tick hook: counts the mode 0 ticks it sees") {
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
    CHECK(host::pacing::draw_tick_count() == 0);
    reset_game(0, 0);
    host::pacing::draw_tick_point();
    host::pacing::draw_tick_point();
    host::pacing::draw_tick_point();
    CHECK(host::pacing::draw_tick_count() == 3);
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
    CHECK(host::pacing::draw_tick_count() == 0);
}

TEST_CASE("draw tick hook: draw_tick_config takes --catch-up, but never in a deterministic run") {
    host::Options o;
    CHECK(o.catch_up_ticks == 1u);
    CHECK_FALSE(host::pacing::draw_tick_config(o).active());
    o.catch_up_ticks = 3;
    CHECK(host::pacing::draw_tick_config(o).active());
    CHECK(host::pacing::draw_tick_config(o).catch_up_ticks == 3u);
    o.deterministic = true;   // the command line refuses this pair; the hook refuses it too
    CHECK_FALSE(host::pacing::draw_tick_config(o).active());
}

TEST_CASE("draw tick hook: install_draw_tick adds the game patch for catch-up and for nothing else") {
    std::vector<host::lockstep::GameReplacement> replacements;
    host::pacing::install_draw_tick(DrawTickConfig{}, replacements);
    CHECK(replacements.empty());
    DrawTickConfig config;
    config.catch_up_ticks = 3;
    host::pacing::install_draw_tick(config, replacements);
    REQUIRE(replacements.size() == 1);
    CHECK(std::string(replacements[0].name) == "draw_tick");
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
}

namespace {
std::vector<uint32_t> g_phase_ticks;
void record_phase(uint32_t tick) {
    // The phase observer runs first: before the observer and before game+0x74 can be set.
    CHECK(g_observed.empty());
    g_phase_ticks.push_back(tick);
}
}  // namespace

TEST_CASE("M18-D1: the phase observer sees each tick first and makes the hook active on its own") {
    DrawTickConfig config;
    config.phase_tick = &record_phase;
    CHECK(config.active());   // with skipping and catch-up off
    config.on_tick = [](uint32_t tick) { g_observed.push_back(tick); };
    host::pacing::set_draw_tick(fake_services(), config);
    g_phase_ticks.clear();
    reset_game(41, 0);
    host::pacing::draw_tick_point();
    CHECK(g_phase_ticks == std::vector<uint32_t>{41});
    CHECK(g_observed == std::vector<uint32_t>{41});
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);   // the timers never skip a draw
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
}

TEST_CASE("M18-D1: draw_tick_config takes --game-phase-timers in normal mode only") {
    host::Options o;
    o.game_phase_timers = true;
    CHECK(host::pacing::draw_tick_config(o).phase_tick == &host::pacing::phase_draw_tick);
    CHECK(host::pacing::draw_tick_config(o).active());
    o.deterministic = true;   // the command line refuses this pair; the hook refuses it too
    CHECK(host::pacing::draw_tick_config(o).phase_tick == nullptr);
    CHECK_FALSE(host::pacing::draw_tick_config(o).active());
}

TEST_CASE("M19-D5: with overlap_decides the tail's decision runs the policy and counts, and the hook does neither") {
    DrawTickConfig config;
    config.catch_up_ticks = 3;
    config.overlap_decides = true;
    host::pacing::set_draw_tick(fake_services(), config);
    reset_game(10, 0);
    g_clock_ns = 5'000 * kMs;
    CHECK_FALSE(host::pacing::draw_tick_overlap_decision());   // the first tick anchors the policy
    g_clock_ns += 40 * kMs;                                    // 23 ms behind the fixed rate
    CHECK(host::pacing::draw_tick_overlap_decision());
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);  // no game flag: a tick drawn anyway is presented
    CHECK(host::pacing::draw_tick_count() == 2);
    // The hook (on the draw thread, inside a posted tail) neither asks the policy nor counts the tick again.
    host::pacing::draw_tick_point();
    CHECK(game_dword(host::pacing::kSkipPresentOffset) == 0);
    CHECK(host::pacing::draw_tick_count() == 2);
    // The game's own unpresented tick is never answered with a skip.
    game_dword(host::pacing::kSkipPresentOffset) = 1;
    g_clock_ns += 40 * kMs;
    CHECK_FALSE(host::pacing::draw_tick_overlap_decision());
    // Without the option the decision is inert.
    host::pacing::set_draw_tick(fake_services(), DrawTickConfig{});
    CHECK_FALSE(host::pacing::draw_tick_overlap_decision());
    // draw_tick_config sets it from --overlap-skip-draw with --draw-thread overlap and --catch-up above 1.
    host::Options o;
    o.draw_thread = host::DrawThread::Overlap;
    o.overlap_skip_draw = true;
    o.catch_up_ticks = 2;
    CHECK(host::pacing::draw_tick_config(o).overlap_decides);
    o.catch_up_ticks = 1;
    CHECK_FALSE(host::pacing::draw_tick_config(o).overlap_decides);
}
