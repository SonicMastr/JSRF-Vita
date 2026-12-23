// The frame's split entries, D3DDevice_Swap and HostSkipDraw (spec M30 section 12), with a real second thread as the
// device thread.
#include <stdint.h>

#include <atomic>
#include <chrono>
#include <thread>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "doctest.h"
#include "engine.h"
#include "entry_points.h"
#include "fake_device_layer.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;
using test::eventually;

namespace {

uint64_t waits_of(uint32_t entry) { return jet2::calls::counters().waits[entry]; }

// Holds the fake's draws until `condition` of the other side, or two seconds: the test fails and does not hang.
class HeldDraws {
public:
    HeldDraws() { fake::hold_draws(true); }
    ~HeldDraws() {
        fake::hold_draws(false);
        if (releaser_.joinable()) releaser_.join();
    }
    // Lets the draws through once `delay` has passed, from another thread.
    void release_after(std::chrono::milliseconds delay) {
        releaser_ = std::thread([delay] {
            std::this_thread::sleep_for(delay);
            fake::hold_draws(false);
        });
    }

private:
    std::thread releaser_;
};

}  // namespace

TEST_CASE("jet2_calls_wait_played returns once every record is played") {
    Engine engine(Mode::Thread);
    HeldDraws held;
    D3DDevice_DrawVertices(4, 0, 3);
    held.release_after(std::chrono::milliseconds(20));
    jet2_calls_wait_played();
    REQUIRE(fake::device_calls().size() == 1);
    CHECK_FALSE(fake::device_calls()[0].on_game_thread);
}

TEST_CASE("Swap waits for every record, then runs Jet2's function on the game thread") {
    Engine engine(Mode::Thread);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_Swap(0);
    const std::vector<std::string> texts = fake::device_texts();
    REQUIRE(texts.size() == 2);
    CHECK(texts[1] == "D3DDevice_Swap 0x0");
    CHECK_FALSE(fake::device_calls()[0].on_game_thread);
    CHECK(fake::device_calls()[1].on_game_thread);
    CHECK(waits_of(JET2_WAITING_D3DDevice_Swap) == 1);
}

TEST_CASE("HostSkipDraw waits for every record and gives Jet2's answer") {
    Engine engine(Mode::Thread);
    fake::set_skip_draw_answer(1);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(HostSkipDraw() == 1);
    const std::vector<std::string> texts = fake::device_texts();
    REQUIRE(texts.size() == 2);
    CHECK(texts[1] == "HostSkipDraw");
    CHECK(fake::device_calls()[1].on_game_thread);
    CHECK(waits_of(JET2_WAITING_HostSkipDraw) == 1);
}
