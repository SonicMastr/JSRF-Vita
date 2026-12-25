// The frame in flight (spec M30 section 12): D3DDevice_Swap records the device's part of Jet2's Present and returns
// while the device thread plays it, and waits only for the frame before. HostSkipDraw is the game thread's own. With a
// real second thread as the device thread.
#include <stdint.h>
#include <stdlib.h>

#include <atomic>
#include <chrono>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "device_layer.h"
#include "device_side.h"
#include "doctest.h"
#include "engine.h"
#include "entry_points.h"
#include "fake_device_layer.h"
#include "game_side.h"
#include "recording.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;
using test::Environment;
using test::eventually;
using test::returns_while_held;

namespace {

uint64_t waits_of(uint32_t entry) { return jet2::calls::counters().waits[entry]; }

// Holds the fake's draws, or Present's device part, until the end of the test; release_after() lets them through once
// `delay` has passed, from another thread. Declared after the engine, so that it releases before the engine stops.
class Held {
public:
    explicit Held(void (*gate)(bool)) : gate_(gate) { gate_(true); }
    ~Held() {
        if (releaser_.joinable()) releaser_.join();
        gate_(false);
    }
    void release_after(std::chrono::milliseconds delay) {
        releaser_ = std::thread([this, delay] {
            std::this_thread::sleep_for(delay);
            released_ = true;
            gate_(false);
        });
    }
    bool released() const { return released_; }

private:
    void (*gate_)(bool);
    std::atomic<bool> released_{false};
    std::thread releaser_;
};

std::vector<std::string> lines_with(const Engine& engine, const char* text) {
    std::vector<std::string> found;
    for (const std::string& line : engine.platform.lines())
        if (line.find(text) != std::string::npos) found.push_back(line);
    return found;
}

}  // namespace

TEST_CASE("flight: Swap returns while its frame is unplayed, and the game part runs before the device part") {
    Engine engine(Mode::Thread);
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 3);
        D3DDevice_Swap(0);
    }));
    REQUIRE(fake::game_calls().size() == 1);
    CHECK(fake::game_calls()[0].text == "present_game");
    CHECK(fake::game_calls()[0].on_game_thread);
    CHECK(fake::device_parts_ended() == 0);
    CHECK(waits_of(JET2_WAITING_D3DDevice_Swap) == 0);
    CHECK(fake::swaps().empty());   // not Jet2's whole function
    fake::hold_draws(false);
    jet2_calls_wait_played();
    REQUIRE(fake::device_calls().size() == 2);
    CHECK(fake::device_calls()[1].text == "present_device");
    CHECK_FALSE(fake::device_calls()[1].on_game_thread);
    CHECK(fake::game_calls()[0].sequence < fake::device_calls()[1].sequence);
}

TEST_CASE("flight: the next Swap waits for the frame before to end") {
    Engine engine(Mode::Thread);
    Held present(fake::hold_present);
    present.release_after(std::chrono::milliseconds(200));
    D3DDevice_Swap(0);
    CHECK_FALSE(present.released());   // the first frame has none before it
    D3DDevice_Swap(0);
    CHECK(present.released());
    CHECK(fake::device_parts_ended() >= 1);
    CHECK(jet2::calls::counters().frame_waits == 1);
    CHECK(jet2::calls::counters().frame_wait_us >= 100000);
}

TEST_CASE("flight: the next frame's draws see the flags that the frame's game part computed") {
    Engine engine(Mode::Thread);
    Held present(fake::hold_present);
    fake::set_game_flags(true, false);
    D3DDevice_Swap(0);
    fake::set_game_flags(false, true);   // the game goes on at once
    D3DDevice_DrawVertices(4, 0, 3);
    present.release_after(std::chrono::milliseconds(10));
    jet2_calls_wait_played();
    REQUIRE(fake::device_calls().size() == 2);
    CHECK_FALSE(fake::device_calls()[0].menu);   // the frame's own end draws with the flags from before it
    CHECK(fake::device_calls()[1].menu);
    CHECK_FALSE(fake::device_calls()[1].stage);
}

TEST_CASE("flight: a draw sees the ticks of when it was recorded, and a count crosses once a change") {
    Engine engine(Mode::Thread);
    fake::set_ticks(5);
    Held draws(fake::hold_draws);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_Swap(0);
    fake::set_ticks(6);
    CHECK(jet2_calls_ticks() == 6);   // the game thread's ticks are the game's
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_DrawVertices(4, 0, 3);
    // Ticks, draw, draw, PresentFrame, FrameFlags, Ticks, draw, draw
    CHECK(jet2::calls::counters().records == 8);
    draws.release_after(std::chrono::milliseconds(0));
    jet2_calls_wait_played();
    REQUIRE(fake::device_calls().size() == 5);
    const unsigned long expected[] = {5, 5, 5, 6, 6};
    for (int i = 0; i < 5; i++) {
        CAPTURE(i);
        CHECK(fake::device_calls()[i].ticks == expected[i]);
    }
}

TEST_CASE("flight: a Swap with flags 2 records nothing and calls nothing") {
    Engine engine(Mode::Thread);
    D3DDevice_Swap(2);
    CHECK(jet2::calls::counters().records == 0);
    CHECK(fake::device_calls().empty());
    CHECK(fake::game_calls().empty());
    CHECK(fake::swaps().empty());
    CHECK(fake::phase_present_ends() == 0);
}

TEST_CASE("flight: with JET2_FRAME_IN_FLIGHT=0 or a test switch set, Swap waits and runs Jet2's, and the log says why") {
    const struct {
        const char* name;
        const char* value;
        const char* why;
    } switches[] = {{"JET2_FRAME_IN_FLIGHT", "0", "JET2_FRAME_IN_FLIGHT=0"},
                    {"JSRF_SHOT", "5", "JSRF_SHOT is set"},
                    {"JSRF_CAPTURE", "p1,p4", "JSRF_CAPTURE is set"},
                    {"JSRF_BURST", "3", "JSRF_BURST is set"},
                    {"JSRF_REPORT", "2", "JSRF_REPORT is set"}};
    for (const auto& one : switches) {
        CAPTURE(one.name);
        const Environment set(one.name, one.value);
        Engine engine(Mode::Thread);
        CHECK(engine.platform.lines() ==
              std::vector<std::string>{"calls: mode thread, ring 4 KB",
                                       std::string("calls: frames are not in flight: ") + one.why});
        D3DDevice_DrawVertices(4, 0, 3);
        D3DDevice_Swap(0);
        REQUIRE(fake::swaps().size() == 1);
        CHECK(fake::swaps()[0].on_game_thread);
        CHECK(waits_of(JET2_WAITING_D3DDevice_Swap) == 1);
        REQUIRE(fake::device_calls().size() == 2);
        CHECK_FALSE(fake::device_calls()[0].on_game_thread);
        CHECK(fake::device_calls()[1].on_game_thread);   // the whole of Present, on the game thread
    }
}

TEST_CASE("flight: JET2_FRAME_IN_FLIGHT=1 leaves the frames in flight, and no line says otherwise") {
    const Environment set("JET2_FRAME_IN_FLIGHT", "1");
    Engine engine(Mode::Thread);
    CHECK(engine.platform.lines() == std::vector<std::string>{"calls: mode thread, ring 4 KB"});
    D3DDevice_Swap(0);
    CHECK(fake::swaps().empty());
}

TEST_CASE("flight: HostSkipDraw does not wait for the device thread") {
    Engine engine(Mode::Thread);
    fake::set_skip_draw_answer(1);
    int answer = 0;
    CHECK(returns_while_held([&] {
        D3DDevice_DrawVertices(4, 0, 3);
        answer = HostSkipDraw();
    }));
    CHECK(answer == 1);
    CHECK(waits_of(JET2_WAITING_HostSkipDraw) == 0);
    fake::hold_draws(false);
}

TEST_CASE("flight: HostSkipDraw waits for every record before a new tick rate") {
    Engine engine(Mode::Thread);
    fake::set_tick_rate_pending(true);
    Held draws(fake::hold_draws);
    D3DDevice_DrawVertices(4, 0, 3);
    draws.release_after(std::chrono::milliseconds(20));
    HostSkipDraw();
    CHECK(draws.released());
    CHECK(waits_of(JET2_WAITING_HostSkipDraw) == 1);
    REQUIRE(fake::game_calls().size() == 1);
    REQUIRE(fake::device_calls().size() == 1);
    CHECK(fake::device_calls()[0].sequence < fake::game_calls()[0].sequence);
}

TEST_CASE("check: HostSkipDraw does not look at the reads, since thread mode does not wait there") {
    static uint8_t memory[16];
    Engine engine(Mode::Check);
    fake::set_draw_reads(memory, sizeof memory, 1);
    D3DDevice_DrawVertices(4, 0, 3);
    memory[0]++;
    HostSkipDraw();
    CHECK(jet2::calls::counters().check_differences == 0);
    jet2_calls_enter_waiting(JET2_WAITING_HostSetVSync);
    CHECK(jet2::calls::counters().check_differences == 1);
}

TEST_CASE("flight: the game part's settings change finds every record played") {
    Engine engine(Mode::Thread);
    fake::set_settings_pending(true);
    Held present(fake::hold_present);
    present.release_after(std::chrono::milliseconds(20));
    D3DDevice_Swap(0);
    CHECK(fake::device_parts_ended_at_settings() == 1);
}

TEST_CASE("flight: a waiting entry in the next frame waits for the frame before") {
    Engine engine(Mode::Thread);
    Held present(fake::hold_present);
    D3DDevice_DrawVertices(4, 0, 3);
    D3DDevice_Swap(0);
    present.release_after(std::chrono::milliseconds(20));
    HostSetVSync(true);
    CHECK(present.released());
    REQUIRE(fake::device_calls().size() == 3);
    CHECK(fake::device_calls()[1].text == "present_device");
    CHECK(fake::device_calls()[2].text == "HostSetVSync 0x1");
    CHECK(fake::device_calls()[1].sequence < fake::device_calls()[2].sequence);
}

TEST_CASE("flight: what follows the frame's end does not wait for the next frame to be seen") {
    Engine engine(Mode::Thread);
    fake::set_ticks(3);
    D3DDevice_Swap(0);
    CHECK(eventually([] { return fake::frame_flags_played() == 1; }));
}

TEST_CASE("flight: the device thread starts on the frame's end while the game part runs") {
    Engine engine(Mode::Thread);
    D3DDevice_DrawVertices(4, 0, 3);
    jet2_calls_wait_played();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));   // longer than the device thread looks before it sleeps
    fake::set_game_part_waits_for_device(true);
    D3DDevice_Swap(0);
    CHECK(fake::game_part_saw_the_device_part());
}

TEST_CASE("flight: Swap counts the frame for the calls line and marks the present's end") {
    Engine engine(Mode::Thread, true);
    D3DDevice_Swap(0);
    CHECK(fake::phase_present_ends() == 1);
    engine.platform.fake_time_us = 3000000;
    D3DDevice_Swap(0);
    CHECK(fake::phase_present_ends() == 2);
    const std::vector<std::string> lines = lines_with(engine, "a frame:");
    REQUIRE(lines.size() == 1);
    CHECK(lines[0].find("calls: thread; a frame: 2.0 records, ") == 0);
}

TEST_CASE("inline: Swap is Jet2's whole function, and both copies of the flags follow") {
    Engine engine;
    fake::set_game_flags(true, true);
    D3DDevice_Swap(0);
    REQUIRE(fake::swaps().size() == 1);
    CHECK(fake::swaps()[0].on_game_thread);
    int menu = 0, stage = 0;
    jet2game_frame_flags(&menu, &stage);
    CHECK(menu == 1);
    CHECK(stage == 1);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(fake::device_calls().back().menu);
    CHECK(fake::device_calls().back().stage);
    CHECK(jet2::calls::counters().records == 0);
}

namespace {

// A game's frames: draws with state words between them, the flags and ticks changing before and after each Swap, and
// now and then HostSkipDraw or a Swap that presents nothing.
void play_frames(uint32_t frames) {
    std::mt19937 random(99);
    unsigned long ticks = 0;
    for (uint32_t frame = 0; frame < frames; frame++) {
        for (uint32_t draws = random() % 4; draws > 0; draws--) {
            if (random() % 3 == 0) D3D__RenderState[random() % 146] = random() % 4;
            D3DDevice_DrawVertices(4, 0, random() % 30);
        }
        if (random() % 4 == 0) HostSkipDraw();
        fake::set_ticks(ticks += random() % 3);
        fake::set_game_flags(random() & 1, random() & 1);
        D3DDevice_Swap(random() % 8 == 0 ? 2 : 0);
        fake::set_game_flags(random() & 1, random() & 1);   // the game goes on
    }
}

struct Run {
    std::vector<std::string> device, game;
};

Run run_in(Mode mode) {
    Engine engine(mode);
    play_frames(2000);
    jet2::calls::stop();
    Run run;
    run.device = fake::device_lines();
    for (const fake::Call& call : fake::game_calls()) run.game.push_back(call.text);
    return run;
}

}  // namespace

// ---- the frame phases -----------------------------------------------------------------------------------------------

TEST_CASE("flight: the game thread marks a frame's first draw as it records it") {
    // device/phase_marks.cpp keeps the first mark after a present: here every draw call makes one
    static const uint16_t indices[] = {0, 1, 2};   // the replay reads them, as the game's index buffers
    static const float data[9] = {};
    for (Mode mode : {Mode::Inline, Mode::Check, Mode::Thread}) {
        CAPTURE(static_cast<int>(mode));
        Engine engine(mode);
        D3DDevice_DrawVertices(4, 0, 3);
        D3DDevice_DrawVerticesUP(4, 3, data, 12);
        D3DDevice_DrawIndexedVertices(4, 3, indices);
        D3DDevice_End();
        CHECK(fake::first_draw_marks().all == 4);
        CHECK(fake::first_draw_marks().on_game_thread == 4);
    }
}

TEST_CASE("flight: frames drawn with one in flight are those of inline, flags and ticks included") {
    const Run inline_run = run_in(Mode::Inline);
    const Run thread_run = run_in(Mode::Thread);
    CHECK(inline_run.device.size() > 2000);
    CHECK(inline_run.game == thread_run.game);
    REQUIRE(inline_run.device.size() == thread_run.device.size());
    for (size_t i = 0; i < inline_run.device.size(); i++) {
        if (inline_run.device[i] == thread_run.device[i]) continue;
        CAPTURE(i);
        CHECK(inline_run.device[i] == thread_run.device[i]);
        break;
    }
}

TEST_CASE("frame phases: a draw makes the mark only while the frame's first draw is waited for (JET2_M61_MARK)") {
    // device/phase_marks.cpp sets the flag at a present's end and clears it in the first mark: the call of every draw
    // after that was the mark's whole cost
    for (const char* when_due : {"1", "0"}) {
        CAPTURE(when_due);
        const test::Switched way("JET2_M61_MARK", when_due);
        test::LowMemory memory;   // before the engine: the device thread reads it until the engine has stopped
        test::Engine engine(jet2::calls::Mode::Thread);
        test::Resource vertices{1, memory.address(), 0}, indices{1, memory.address() + 1024, 0};
        const auto every_draw = [&] {
            D3DDevice_DrawVertices(4, 0, 3);
            D3DDevice_DrawVerticesUP(4, 3, memory.bytes(), 12);
            D3DDevice_DrawIndexedVertices(4, 3, memory.bytes() + 1024);
            D3DDevice_End();
            REQUIRE(jet2_draw_mesh(&vertices, &indices, 16, 5, 3, 0));
        };
        jet2::calls::first_draw_due = false;
        every_draw();
        CHECK(fake::first_draw_marks().all == (when_due[0] == '1' ? 0u : 5u));
        jet2::calls::first_draw_due = true;
        const uint32_t before = fake::first_draw_marks().all;
        every_draw();
        CHECK(fake::first_draw_marks().all == before + 5);
    }
}
