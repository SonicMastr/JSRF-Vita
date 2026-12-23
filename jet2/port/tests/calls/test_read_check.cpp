// check mode (spec M30-D10): as inline, and what a draw read that is not kept is hashed again at the next waiting
// point. A change there is what thread mode's replay could have read wrongly.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <string>
#include <vector>

#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "test_engine.h"
#include "waiting_names.h"

using jet2::calls::Mode;
using test::Engine;

namespace {

uint8_t s_vertices[64];

// One draw of the game's, always from the same call. The empty asm keeps the call from becoming a jump, after which the
// draw's caller would be the caller of this function.
__attribute__((noinline)) void draw() {
    D3DDevice_DrawVertices(4, 0, 3);
    __asm__ volatile("");
}

void wait_here() { jet2_calls_enter_waiting(JET2_WAITING_D3DDevice_Swap); }

uint64_t differences() { return jet2::calls::counters().check_differences; }

// The line check mode logs for a changed range of s_vertices, with the caller of the first draw.
std::string changed_line(size_t bytes, const void* memory) {
    char line[160];
    snprintf(line, sizeof line, "calls: check: %zu bytes at %p changed after the draw called from %p", bytes, memory,
             fake::device_calls()[0].caller);
    return line;
}

std::vector<std::string> check_lines(const Engine& engine) {
    std::vector<std::string> lines;
    for (const std::string& line : engine.platform.lines())
        if (line.find("calls: check:") == 0) lines.push_back(line);
    return lines;
}

}  // namespace

TEST_CASE("check: memory a draw read and nobody changed is not reported") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
    draw();
    wait_here();
    CHECK(check_lines(engine).empty());
    CHECK(differences() == 0);
}

TEST_CASE("check: a changed byte is reported once with the draw's caller, and counted each time") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    s_vertices[3] = 9;
    wait_here();
    REQUIRE(fake::device_calls().size() == 1);
    CHECK(check_lines(engine) == std::vector<std::string>{changed_line(32, s_vertices)});
    CHECK(differences() == 1);

    draw();   // the same call of the game's
    s_vertices[3] = 10;
    wait_here();
    CHECK(differences() == 2);
    CHECK(check_lines(engine).size() == 1);
}

TEST_CASE("check: an announcement checks too, and what was checked is forgotten") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 16, 1);
    draw();
    jet2_calls_before_announcement();   // checked before the game writes: still the same
    s_vertices[0] = 2;
    wait_here();
    CHECK(differences() == 0);

    draw();
    s_vertices[0] = 3;
    jet2_calls_before_announcement();
    CHECK(differences() == 1);
}

TEST_CASE("check: a range is noted once a draw, and once for each draw that reads it") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 8, 3);
    draw();
    s_vertices[1] = 2;
    wait_here();
    CHECK(differences() == 1);

    draw();
    draw();
    s_vertices[1] = 3;
    wait_here();
    CHECK(differences() == 3);
}

TEST_CASE("check: what the engine's own log line frees is not a change of the game's") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    // on the Vita a logger that frees memory announces it (jet2_memory_releasing), in the middle of the check
    engine.platform.on_log = [] { jet2_calls_before_announcement(); };
    draw();
    s_vertices[3] = 9;
    wait_here();
    CHECK(differences() == 1);   // counted once
    CHECK(check_lines(engine).size() == 1);
    engine.platform.on_log = nullptr;
}

TEST_CASE("check: the other modes keep nothing") {
    for (Mode mode : {Mode::Inline, Mode::Thread}) {
        CAPTURE(static_cast<int>(mode));
        Engine engine(mode);
        memset(s_vertices, 1, sizeof s_vertices);
        fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
        draw();
        wait_here();   // in thread mode the draw is played by now
        s_vertices[3] = 9;
        wait_here();
        CHECK(differences() == 0);
        CHECK(check_lines(engine).empty());
    }
}
