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

// ---- across a frame's end (spec M30-D22) ----------------------------------------------------------------------------
// Thread mode plays a frame as late as during the next one, so what it read is looked at again at the Swap after its
// own, not at its own.

TEST_CASE("check: a frame's reads are looked at again at the Swap after its own") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    D3DDevice_Swap(0);
    CHECK(differences() == 0);
    s_vertices[3] = 9;   // thread mode could still be playing that frame
    D3DDevice_Swap(0);
    CHECK(differences() == 1);
    REQUIRE(fake::device_calls().size() >= 1);
    CHECK(check_lines(engine) == std::vector<std::string>{changed_line(32, s_vertices)});
    D3DDevice_Swap(0);
    CHECK(differences() == 1);   // looked at once
}

TEST_CASE("check: a change before the frame's own Swap counts at the next one") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    s_vertices[3] = 9;
    D3DDevice_Swap(0);
    CHECK(differences() == 0);
    D3DDevice_Swap(0);
    CHECK(differences() == 1);
}

TEST_CASE("check: a change after the next Swap is not one") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    s_vertices[3] = 9;
    D3DDevice_Swap(0);
    wait_here();
    CHECK(differences() == 0);
}

TEST_CASE("check: each frame's reads are kept apart") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 16, 1);
    draw();
    D3DDevice_Swap(0);
    fake::set_draw_reads(s_vertices + 32, 16, 1);
    draw();
    s_vertices[0] = 2;    // what the first frame read
    s_vertices[32] = 2;   // and the second
    D3DDevice_Swap(0);
    CHECK(differences() == 1);
    D3DDevice_Swap(0);
    CHECK(differences() == 2);
}

TEST_CASE("check: a waiting entry in the next frame looks at once, and the next Swap does not again") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    D3DDevice_Swap(0);
    s_vertices[3] = 9;
    wait_here();
    CHECK(differences() == 1);
    D3DDevice_Swap(0);
    D3DDevice_Swap(0);
    CHECK(differences() == 1);
}

TEST_CASE("check: unchanged memory read across frames counts nothing") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
    for (int frame = 0; frame < 3; frame++) {
        draw();
        D3DDevice_Swap(0);
    }
    wait_here();
    CHECK(differences() == 0);
    CHECK(check_lines(engine).empty());
}

TEST_CASE("check: a Swap that presents nothing ends no frame") {
    Engine engine(Mode::Check);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, 32, 1);
    draw();
    D3DDevice_Swap(2);
    s_vertices[3] = 9;
    D3DDevice_Swap(0);
    CHECK(differences() == 0);
    D3DDevice_Swap(0);
    CHECK(differences() == 1);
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

// ---- dynamic vertex buffers (spec M30-D13, D16) ---------------------------------------------------------------------

namespace {

const fake::Call& last_call() { return fake::device_calls().back(); }

std::vector<uint8_t> bytes_at(const uint8_t* from, size_t count) { return std::vector<uint8_t>(from, from + count); }

}  // namespace

TEST_CASE("check: a draw from a dynamic buffer is made at once as the draw of its copy") {
    Engine engine(Mode::Check);
    test::LowMemory memory;
    memory.number();
    test::Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    fake::keep_drawn_vertices(true);
    D3DDevice_DrawVertices(4, 1, 3);
    CHECK(last_call().text == "D3DDevice_DrawVerticesUP 0x4 0x3 0xc" + fake::bytes_text(memory.bytes() + 12, 36));
    CHECK(last_call().vertices == bytes_at(memory.bytes() + 12, 36));
    const uint16_t indices[] = {2, 4, 3};
    D3DDevice_DrawIndexedVertices(4, 3, indices);
    const uint16_t rebased[] = {0, 2, 1};
    CHECK(last_call().text ==
          "D3DDevice_DrawIndexedVerticesUP 0x4 0x3 0xc" + fake::bytes_text(rebased, sizeof rebased));
    std::vector<uint8_t> expected = bytes_at(memory.bytes() + 2 * 12, 12);
    for (int vertex : {4, 3}) {
        const std::vector<uint8_t> more = bytes_at(memory.bytes() + vertex * 12, 12);
        expected.insert(expected.end(), more.begin(), more.end());
    }
    CHECK(last_call().vertices == expected);
    CHECK(jet2::calls::counters().copied_draws == 2);
}

TEST_CASE("check: a dynamic buffer's lock and draw do not look at the reads") {
    Engine engine(Mode::Check);
    test::LowMemory memory;
    test::Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    D3DDevice_SetStreamSource(0, nullptr, 0);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
    draw();   // by reference: it notes s_vertices
    D3DDevice_SetStreamSource(0, &buffer, 12);
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 0, 0, &data, 0);
    D3DDevice_DrawVertices(4, 0, 3);
    s_vertices[0] = 2;
    wait_here();
    CHECK(differences() == 1);
}

TEST_CASE("check: a dynamic draw made by reference looks at the reads and notes none") {
    Engine engine(Mode::Check);
    test::LowMemory memory;
    test::Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    D3DDevice_SetStreamSource(0, nullptr, 0);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
    draw();
    s_vertices[0] = 2;
    D3DDevice_SetStreamSource(0, &buffer, 12);
    fake::set_single_stream(false);
    D3DDevice_DrawVertices(4, 0, 3);   // by reference: thread mode waits here
    CHECK(differences() == 1);
    s_vertices[0] = 3;
    wait_here();
    CHECK(differences() == 1);   // thread mode made it at once
}

TEST_CASE("check: each split entry counts an answer that is not Jet2's") {
    Engine engine(Mode::Check);
    test::Resource a{3, 0x1000, 0}, b{3, 0x2000, 0}, depth{3, 0x3000, 0};
    test::bound_targets(a, depth);
    fake::set_bars(2.0f, 2.0f);
    CHECK(D3DResource_Release(&b) == 2);
    D3DDevice_SetRenderTarget(&b, &depth);
    CHECK(HostWindowBar() == 2.0f);
    CHECK(HostHudBar() == 2.0f);
    CHECK(jet2::calls::counters().answers_differing == 0);

    fake::set_release_answer_shift(1);
    CHECK(D3DResource_Release(&b) == 3);   // the game has Jet2's answer
    CHECK(jet2::calls::counters().answers_differing == 1);
    fake::set_render_target_ignored(true);
    D3DDevice_SetRenderTarget(&a, &depth);
    CHECK(jet2::calls::counters().answers_differing == 2);
    fake::set_bars(2.0f, 3.0f);
    CHECK(HostWindowBar() == 2.0f);
    CHECK(jet2::calls::counters().answers_differing == 3);
    CHECK(HostHudBar() == 2.0f);
    CHECK(jet2::calls::counters().answers_differing == 4);
}

TEST_CASE("check: SetRenderTarget does not look at the reads") {
    Engine engine(Mode::Check);
    test::Resource a{1, 0x1000, 0}, b{2, 0x2000, 0}, depth{2, 0x3000, 0};
    test::bound_targets(b, depth);
    memset(s_vertices, 1, sizeof s_vertices);
    fake::set_draw_reads(s_vertices, sizeof s_vertices, 1);
    draw();
    D3DDevice_SetRenderTarget(&a, &depth);
    s_vertices[0] = 2;
    wait_here();
    CHECK(differences() == 1);
}

TEST_CASE("check: a lock that answers another pointer than Jet2's is counted") {
    Engine engine(Mode::Check);
    test::LowMemory memory;
    test::Resource buffer{1, memory.address(), 0};
    test::make_dynamic(buffer);
    uint8_t* data = nullptr;
    D3DVertexBuffer_Lock(&buffer, 8, 0, &data, 0);
    CHECK(data == memory.bytes() + 8);
    CHECK(jet2::calls::counters().answers_differing == 0);
    fake::set_lock_answer_shift(4);
    D3DVertexBuffer_Lock(&buffer, 8, 0, &data, 0);
    CHECK(data == memory.bytes() + 12);   // the game has Jet2's answer
    CHECK(jet2::calls::counters().answers_differing == 1);
}
