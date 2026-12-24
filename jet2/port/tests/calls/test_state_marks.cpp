// The marks of the state arrays (calls/state_marks.h): naming an array to write a word marks the word, reading marks
// nothing, and an address that is taken marks the whole array.
#include <stdint.h>
#include <string.h>

#include <vector>

#include "../../profile/ab_switch.h"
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

// What `write` leaves marked when nothing was: the words of the one index space, 0..145 the render states, then the
// texture states.
template <typename Write>
std::vector<uint32_t> marked_by(Write write) {
    state_marks = StateMarks::none();
    write();
    std::vector<uint32_t> words;
    for (uint32_t i = 0; i < kRenderStateWords; i++)
        if (state_marks.render[i / kMarkBits] & 1u << (i % kMarkBits)) words.push_back(i);
    for (uint32_t i = 0; i < kTextureStateWords; i++)
        if (state_marks.texture[i / kMarkBits] & 1u << (i % kMarkBits)) words.push_back(kRenderStateWords + i);
    return words;
}

// The words of a whole array.
std::vector<uint32_t> all_of(uint32_t first, uint32_t count) {
    std::vector<uint32_t> words(count);
    for (uint32_t i = 0; i < count; i++) words[i] = first + i;
    return words;
}
std::vector<uint32_t> all_render() { return all_of(0, kRenderStateWords); }
std::vector<uint32_t> all_texture() { return all_of(kRenderStateWords, kTextureStateWords); }

constexpr uint32_t texture_word(uint32_t stage, uint32_t state) { return kRenderStateWords + stage * 32 + state; }

using Words = std::vector<uint32_t>;

}  // namespace

TEST_CASE("state marks: a written word is marked, and written") {
    CHECK(marked_by([] { D3D__RenderState[0] = 11; }) == Words{0});
    CHECK(raw_render[0] == 11);
    CHECK(marked_by([] { D3D__RenderState[33] = 12; }) == Words{33});
    CHECK(marked_by([] { D3D__RenderState[145] = 13; }) == Words{145});
    CHECK(raw_render[145] == 13);
    CHECK(marked_by([] { D3D__TextureState[0][7] = 14; }) == Words{texture_word(0, 7)});
    CHECK(marked_by([] { D3D__TextureState[1][0] = 15; }) == Words{texture_word(1, 0)});
    CHECK(marked_by([] { D3D__TextureState[3][31] = 16; }) == Words{texture_word(3, 31)});
    CHECK(raw_texture[3][31] == 16);
    CHECK(marked_by([] {
        for (volatile uint32_t stage = 0; stage < 4; stage++) D3D__TextureState[stage][5] = 1;
    }) == Words{texture_word(0, 5), texture_word(1, 5), texture_word(2, 5), texture_word(3, 5)});
}

TEST_CASE("state marks: reading marks nothing") {
    raw_render[20] = 5;
    raw_texture[1][8] = 6;
    uint32_t render = 0, texture = 0;
    bool larger = false;
    CHECK(marked_by([&] {
        render = D3D__RenderState[20];
        texture = D3D__TextureState[1][8];
        larger = D3D__TextureState[1][8] > 5;
    }) == Words{});
    CHECK(render == 5);
    CHECK(texture == 6);
    CHECK(larger);
}

TEST_CASE("state marks: a word copied from another word marks the one written, and a chain marks each") {
    raw_texture[0][3] = 77;
    CHECK(marked_by([] { D3D__TextureState[3][3] = D3D__TextureState[0][3]; }) == Words{texture_word(3, 3)});
    CHECK(raw_texture[3][3] == 77);
    CHECK(marked_by([] { D3D__RenderState[1] = D3D__RenderState[30] = 4; }) == Words{1, 30});
    CHECK(raw_render[1] == 4);
    CHECK(raw_render[30] == 4);
}

TEST_CASE("state marks: an address may be written through anywhere, so taking one marks the whole array") {
    const uint32_t words[4] = {1, 2, 3, 4};
    CHECK(marked_by([&] { memcpy(&D3D__RenderState[6], words, sizeof words); }) == all_render());
    CHECK(raw_render[6] == 1);
    CHECK(raw_render[9] == 4);
    CHECK(marked_by([&] { memcpy(D3D__RenderState, words, sizeof words); }) == all_render());
    CHECK(raw_render[3] == 4);
    CHECK(marked_by([] { *reinterpret_cast<float*>(&D3D__RenderState[60]) = 1.0f; }) == all_render());
    CHECK(marked_by([&] { memcpy(&D3D__TextureState[2][30], words, sizeof words); }) == all_texture());
    CHECK(marked_by([&] { memcpy(D3D__TextureState[2], words, sizeof words); }) == all_texture());
    CHECK(raw_texture[2][0] == 1);
}

TEST_CASE("state marks: the marks cover the arrays") {
    CHECK(kRenderMarks == 5);    // 146 words
    CHECK(kTextureMarks == 4);   // 128 words, a mark a stage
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
    for (uint32_t mark : state_marks.render) CHECK(mark == 0);
    for (uint32_t mark : state_marks.texture) CHECK(mark == 0);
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

TEST_CASE("state marks: a draw's runs are one record, and a record each with JET2_M33_STATE_ONE=0") {
    for (const bool one : {true, false}) {
        CAPTURE(one);
        const test::Environment switched("JET2_M33_STATE_ONE", one ? "1" : "0");
        jet2::ab::start([](const char*) {});
        Engine engine(Mode::Thread);
        D3DDevice_DrawVertices(4, 0, 3);
        const uint64_t words_before = counters().records_by_type[uint32_t(RecordType::kStateWords)];
        const uint64_t runs_before = counters().records_by_type[uint32_t(RecordType::kStateRuns)];
        const uint32_t value = one ? 5000u : 6000u;   // values no other case leaves behind
        D3D__RenderState[3] = value;
        D3D__RenderState[50] = value + 1;
        D3D__TextureState[1][2] = value + 2;
        D3DDevice_DrawVertices(4, 0, 3);
        jet2_calls_wait_played();
        CHECK(jet2dev_RenderState[3] == value);
        CHECK(jet2dev_RenderState[50] == value + 1);
        CHECK(jet2dev_TextureState[1][2] == value + 2);
        CHECK(counters().records_by_type[uint32_t(RecordType::kStateWords)] - words_before == (one ? 0u : 3u));
        CHECK(counters().records_by_type[uint32_t(RecordType::kStateRuns)] - runs_before == (one ? 1u : 0u));
    }
    jet2::ab::start([](const char*) {});
}

TEST_CASE("state marks: with only changes marked, a write of the word's value marks nothing") {
    raw_render[40] = 3;
    raw_texture[2][9] = 4;
    marks_only_changes = true;
    CHECK(marked_by([] {
              D3D__RenderState[40] = 3;
              D3D__TextureState[2][9] = 4;
          }) == Words{});
    CHECK(marked_by([] { D3D__RenderState[40] = 5; }) == Words{40});
    CHECK(raw_render[40] == 5);
    // there and back is marked: the flush compares with what was sent, and finds nothing
    CHECK(marked_by([] {
              D3D__TextureState[2][9] = 6;
              D3D__TextureState[2][9] = 4;
          }) == Words{texture_word(2, 9)});
    CHECK(raw_texture[2][9] == 4);
    // an address may still be written through anywhere
    CHECK(marked_by([] { memset(&D3D__RenderState[40], 0, 4); }) == all_render());
    marks_only_changes = false;
}

TEST_CASE("state marks: the engine marks only changes, unless JET2_M38_WRITE_COMPARE=0") {
    {
        test::Switched off("JET2_M38_WRITE_COMPARE", "0");
        Engine engine;
        CHECK_FALSE(marks_only_changes);
    }
    {
        Engine engine;
        CHECK(marks_only_changes);
    }
    CHECK_FALSE(marks_only_changes);   // stopped
}
