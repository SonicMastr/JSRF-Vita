// The vertex shader constants the game thread holds back until a draw (calls/held_constants.h, spec M33): a row is
// recorded when it differs from what the device layer holds, neighbours as one record, and whatever else writes the
// device's registers is kept in order with them.
#include <stdint.h>
#include <string.h>

#include <string>
#include <vector>

#include "../../profile/ab_switch.h"
#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "held_constants.h"
#include "test_engine.h"

using jet2::calls::HeldConstants;
using jet2::calls::Mode;
using test::Engine;
using test::numbered_matrix;

namespace {

struct Run {
    uint32_t row, rows;
    bool operator==(const Run& other) const { return row == other.row && rows == other.rows; }
};

std::vector<Run> flush(HeldConstants& held) {
    std::vector<Run> runs;
    held.flush([&](uint32_t row, const uint32_t*, uint32_t rows) { runs.push_back({row, rows}); });
    CHECK_FALSE(held.pending());
    return runs;
}

void write(HeldConstants& held, uint32_t row, uint32_t rows, float value) {
    std::vector<float> data(rows * 4, value);
    held.write(row, data.data(), rows);
}

// The device layer's calls of the constants and of the shader, in order, once the device thread has played everything.
std::vector<std::string> played() {
    jet2_calls_wait_played();
    std::vector<std::string> calls;
    for (const std::string& text : fake::device_texts())
        if (text.find("D3DDevice_SetVertexShader") == 0) calls.push_back(text);
    return calls;
}

std::string constants_at(int32_t index, const float* data, uint32_t count) {
    char scalars[64];
    snprintf(scalars, sizeof scalars, "D3DDevice_SetVertexShaderConstant 0x%x 0x%x", uint32_t(index), count);
    return scalars + fake::bytes_text(data, size_t(count) * 16);
}

void draw() { D3DDevice_DrawVertices(4, 0, 3); }

const float kOne[8] = {1, 2, 3, 4, 5, 6, 7, 8};
const float kOther[8] = {9, 10, 11, 12, 13, 14, 15, 16};

}  // namespace

TEST_CASE("held constants: a row is emitted once, and again only with other bits") {
    HeldConstants held;
    write(held, 5, 1, 1.0f);
    CHECK(held.pending());
    CHECK(flush(held) == std::vector<Run>{{5, 1}});
    write(held, 5, 1, 1.0f);
    CHECK(flush(held).empty());
    write(held, 5, 1, -0.0f);
    CHECK(flush(held) == std::vector<Run>{{5, 1}});
    write(held, 5, 1, 0.0f);   // equal as floats, other bits
    CHECK(flush(held) == std::vector<Run>{{5, 1}});
}

TEST_CASE("held constants: neighbours that differ are one run, over the words of the bitmap and up to the last row") {
    HeldConstants held;
    write(held, 30, 4, 1.0f);
    write(held, 34, 2, 2.0f);
    write(held, 190, 2, 1.0f);
    CHECK(flush(held) == std::vector<Run>{{30, 6}, {190, 2}});
    write(held, 30, 6, 1.0f);   // rows 30 to 33 hold 1 already
    CHECK(flush(held) == std::vector<Run>{{34, 2}});
    write(held, 0, 192, 3.0f);
    CHECK(flush(held) == std::vector<Run>{{0, 192}});
}

TEST_CASE("held constants: rows written elsewhere drop what was pending, and are emitted when written again") {
    HeldConstants held;
    write(held, 0, 8, 1.0f);
    flush(held);
    write(held, 0, 8, 2.0f);
    held.passed(2, 4);
    CHECK(flush(held) == std::vector<Run>{{0, 2}, {6, 2}});
    write(held, 2, 4, 1.0f);   // as emitted before, but the rows hold something else now
    CHECK(flush(held) == std::vector<Run>{{2, 4}});
    held.forget();
    write(held, 7, 1, 2.0f);
    CHECK(flush(held) == std::vector<Run>{{7, 1}});
}

TEST_CASE("held constants: the rows a program carries are unknown once one is selected") {
    HeldConstants held;
    CHECK_FALSE(held.any_program_rows());
    held.program_rows(100, 2);
    held.program_rows(190, 8);   // cut at the last row
    CHECK(held.any_program_rows());
    write(held, 99, 4, 1.0f);
    flush(held);
    held.program_selected();
    write(held, 99, 4, 1.0f);
    CHECK(flush(held) == std::vector<Run>{{100, 2}});
}

TEST_CASE("held constants: a repeated call and a set-and-back record nothing, neighbours are one record") {
    Engine engine(Mode::Thread);
    D3DDevice_SetVertexShaderConstant(0, kOne, 1);
    D3DDevice_SetVertexShaderConstant(1, kOne + 4, 1);
    draw();
    D3DDevice_SetVertexShaderConstant(0, kOne, 2);   // the same
    draw();
    D3DDevice_SetVertexShaderConstant(0, kOther, 1);
    D3DDevice_SetVertexShaderConstant(0, kOne, 1);   // back before any draw
    draw();
    D3DDevice_SetVertexShaderConstant(1, kOther, 1);
    draw();
    CHECK(played() == std::vector<std::string>{constants_at(0, kOne, 2), constants_at(1, kOther, 1)});
}

TEST_CASE("held constants: a wait records what is pending before it") {
    Engine engine(Mode::Thread);
    D3DDevice_SetVertexShaderConstant(3, kOne, 1);
    CHECK(played() == std::vector<std::string>{constants_at(3, kOne, 1)});
    CHECK(played().size() == 1);
}

TEST_CASE("held constants: a program with constants of its own is selected after the writes before it") {
    Engine engine(Mode::Thread);
    jet2_calls_program_constants(101, 1);
    D3DDevice_SetVertexShaderConstant(5, kOne, 1);
    D3DDevice_SetVertexShader(0x77);   // a program: it writes row 101, register 5
    D3DDevice_SetVertexShaderConstant(5, kOne, 1);
    draw();
    D3DDevice_SetVertexShader(0x77);   // said again: it writes its constants again
    draw();
    CHECK(played() == std::vector<std::string>{constants_at(5, kOne, 1), "D3DDevice_SetVertexShader 0x77",
                                               constants_at(5, kOne, 1), "D3DDevice_SetVertexShader 0x77"});
}

TEST_CASE("held constants: a bone palette drops what was pending on its registers") {
    Engine engine(Mode::Thread);
    const test::Matrix bone = numbered_matrix(2);
    D3DDevice_SetVertexShaderConstant(-96, kOne, 2);
    jet2_SetBonePalette(-96, bone.m, 1);
    draw();
    const std::vector<std::string> calls = played();
    REQUIRE(calls.size() == 1);   // the palette's four registers; the two pending ones are overwritten
    CHECK(calls[0].find("D3DDevice_SetVertexShaderConstant 0xffffffa0 0x4 ") == 0);
}

TEST_CASE("held constants: switched off every call is recorded, and switching on leaves nothing stale") {
    const test::Environment off("JET2_M33_CONSTANTS", "0");
    jet2::ab::start([](const char*) {});
    {
        Engine engine(Mode::Thread);
        D3DDevice_SetVertexShaderConstant(0, kOne, 1);
        D3DDevice_SetVertexShaderConstant(0, kOne, 1);
        CHECK(played().size() == 2);
        setenv("JET2_M33_CONSTANTS", "1", 1);
        jet2::ab::start([](const char*) {});
        D3DDevice_SetVertexShaderConstant(0, kOne, 1);   // what is held is not known: recorded
        draw();
        D3DDevice_SetVertexShaderConstant(0, kOne, 1);
        draw();
        CHECK(played().size() == 3);
        D3DDevice_SetVertexShaderConstant(0, kOther, 1);   // pending
        setenv("JET2_M33_CONSTANTS", "0", 1);
        jet2::ab::start([](const char*) {});
        D3DDevice_SetVertexShaderConstant(0, kOne, 1);   // overwrites what was pending
        draw();
        const std::vector<std::string> calls = played();
        REQUIRE(calls.size() == 4);
        CHECK(calls.back() == constants_at(0, kOne, 1));
    }
    jet2::ab::start([](const char*) {});
}
