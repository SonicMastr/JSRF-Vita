// The marks of the state arrays (calls/state_marks.h): naming an array to write a word marks the word's line, reading
// marks nothing, and an address that is taken marks the whole array.
#include <stdint.h>
#include <string.h>

#include "device_side.h"
#include "doctest.h"
#include "entry_points.h"
#include "game_side.h"
#include "state_words.h"

namespace {

// The arrays without their marks: named before test_engine.h gives the names their other meaning.
uint32_t* const raw_render = D3D__RenderState;
uint32_t (*const raw_texture)[32] = D3D__TextureState;

}  // namespace

#include "test_engine.h"

using namespace jet2::calls;
using test::Engine;

namespace {

// What `write` leaves marked when nothing was.
template <typename Write>
StateMarks marked_by(Write write) {
    state_marks = StateMarks{0, 0};
    write();
    return state_marks;
}

bool is(const StateMarks& marks, uint32_t render, uint32_t texture) {
    return marks.render == render && marks.texture == texture;
}

}  // namespace

TEST_CASE("state marks: a written word marks its line of eight, and the word is written") {
    CHECK(is(marked_by([] { D3D__RenderState[0] = 11; }), 1u << 0, 0));
    CHECK(raw_render[0] == 11);
    CHECK(is(marked_by([] { D3D__RenderState[8] = 12; }), 1u << 1, 0));
    CHECK(is(marked_by([] { D3D__RenderState[145] = 13; }), 1u << 18, 0));
    CHECK(raw_render[145] == 13);
    CHECK(is(marked_by([] { D3D__TextureState[0][7] = 14; }), 0, 1u << 0));
    CHECK(is(marked_by([] { D3D__TextureState[1][0] = 15; }), 0, 1u << 4));
    CHECK(is(marked_by([] { D3D__TextureState[3][31] = 16; }), 0, 1u << 15));
    CHECK(raw_texture[3][31] == 16);
}

TEST_CASE("state marks: reading marks nothing") {
    raw_render[20] = 5;
    raw_texture[1][8] = 6;
    uint32_t render = 0, texture = 0;
    bool larger = false;
    CHECK(is(marked_by([&] {
        render = D3D__RenderState[20];
        texture = D3D__TextureState[1][8];
        larger = D3D__TextureState[1][8] > 5;
    }), 0, 0));
    CHECK(render == 5);
    CHECK(texture == 6);
    CHECK(larger);
}

TEST_CASE("state marks: a word copied from another word marks the one written, and a chain marks each") {
    raw_texture[0][3] = 77;
    CHECK(is(marked_by([] { D3D__TextureState[3][3] = D3D__TextureState[0][3]; }), 0, 1u << 12));
    CHECK(raw_texture[3][3] == 77);
    CHECK(is(marked_by([] { D3D__RenderState[1] = D3D__RenderState[30] = 4; }), 1u << 0 | 1u << 3, 0));
    CHECK(raw_render[1] == 4);
    CHECK(raw_render[30] == 4);
}

TEST_CASE("state marks: an address may be written through anywhere, so taking one marks the whole array") {
    const uint32_t words[4] = {1, 2, 3, 4};
    CHECK(is(marked_by([&] { memcpy(&D3D__RenderState[6], words, sizeof words); }), kAllRenderLines, 0));
    CHECK(raw_render[6] == 1);
    CHECK(raw_render[9] == 4);   // in the next line
    CHECK(is(marked_by([&] { memcpy(D3D__RenderState, words, sizeof words); }), kAllRenderLines, 0));
    CHECK(raw_render[3] == 4);
    CHECK(is(marked_by([] { *reinterpret_cast<float*>(&D3D__RenderState[60]) = 1.0f; }), kAllRenderLines, 0));
    CHECK(is(marked_by([&] { memcpy(&D3D__TextureState[2][30], words, sizeof words); }), 0, kAllTextureLines));
    CHECK(is(marked_by([&] { memcpy(D3D__TextureState[2], words, sizeof words); }), 0, kAllTextureLines));
    CHECK(raw_texture[2][0] == 1);
}

TEST_CASE("state marks: the lines cover the arrays and no more") {
    CHECK(kAllRenderLines == (1u << 19) - 1);    // 146 words
    CHECK(kAllTextureLines == (1u << 16) - 1);   // 128 words
}

TEST_CASE("state marks: every word of either array reaches the device with the next draw") {
    Engine engine;
    for (uint32_t i = 0; i < kStateWords; i++) {
        CAPTURE(i);
        if (i < kRenderStateWords) {
            D3D__RenderState[i] = i + 1000;
        } else {
            D3D__TextureState[(i - kRenderStateWords) / 32][(i - kRenderStateWords) % 32] = i + 1000;
        }
        D3DDevice_DrawVertices(4, 0, 3);
        CHECK((i < kRenderStateWords ? jet2dev_RenderState[i] : (&jet2dev_TextureState[0][0])[i - kRenderStateWords]) ==
              i + 1000);
    }
    CHECK(counters().state_words == kStateWords);
    CHECK(is(state_marks, 0, 0));
}

TEST_CASE("state marks: check mode finds a word written without its mark, counts it and sends it") {
    Engine engine(Mode::Check);
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(counters().check_differences == 0);
    D3D__RenderState[7] = 5;
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(counters().check_differences == 0);
    raw_render[7] = 6;
    raw_texture[1][1] = 9;
    D3DDevice_DrawVertices(4, 0, 3);
    CHECK(counters().check_differences == 2);
    CHECK(jet2dev_RenderState[7] == 6);
    CHECK(jet2dev_TextureState[1][1] == 9);
    uint32_t lines = 0;
    for (const std::string& line : engine.platform.lines()) {
        lines += line == "calls: check: state word 7 was written without its mark";
        lines += line == "calls: check: state word 179 was written without its mark";
    }
    CHECK(lines == 2);
}
