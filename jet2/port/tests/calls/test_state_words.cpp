// The state words (spec M30-D4): only the words of the game's two arrays that differ from what the device's hold are
// sent, as runs of consecutive words; the shadow follows them.
#include <stdint.h>
#include <string.h>

#include <initializer_list>
#include <random>
#include <vector>

#include "doctest.h"
#include "records.h"
#include "state_words.h"

using namespace jet2::calls;

namespace {

// One emitted run, with its values copied.
struct Run {
    uint32_t first;
    std::vector<uint32_t> values;
};

// The game's two arrays, as flat words.
struct Arrays {
    uint32_t render[kRenderStateWords] = {};
    uint32_t texture[kTextureStateWords] = {};
};

bool marks_are_clear(const StateMarks& marks) {
    bool clear = true;
    for (uint32_t mark : marks.render) clear &= mark == 0;
    for (uint32_t mark : marks.texture) clear &= mark == 0;
    return clear;
}

// The marks of these words of the one index space.
StateMarks marked(std::initializer_list<uint32_t> words) {
    StateMarks marks = StateMarks::none();
    for (uint32_t word : words) {
        uint32_t* array = word < kRenderStateWords ? marks.render : marks.texture;
        const uint32_t at = word < kRenderStateWords ? word : word - kRenderStateWords;
        array[at / kMarkBits] |= 1u << (at % kMarkBits);
    }
    return marks;
}

// The runs from the marked words; without marks given, every word is marked.
std::vector<Run> flush(StateShadow& shadow, const Arrays& game, StateMarks marks = StateMarks{},
                       bool by_lines = false) {
    std::vector<Run> runs;
    shadow.flush(game.render, game.texture, marks, [&](uint32_t first, const uint32_t* values, uint32_t count) {
        runs.push_back({first, std::vector<uint32_t>(values, values + count)});
    }, by_lines);
    CHECK(marks_are_clear(marks));
    return runs;
}

// A word of the one index space: 0..145 the render states, then 146 + stage * 32 + state.
uint32_t& word_at(Arrays& arrays, uint32_t index) {
    return index < kRenderStateWords ? arrays.render[index] : arrays.texture[index - kRenderStateWords];
}

}  // namespace

TEST_CASE("state words: the index space is 146 render words and then 128 texture words") {
    CHECK(kRenderStateWords == 146);
    CHECK(kTextureStateWords == 4 * 32);
    CHECK(kStateWords == kRenderStateWords + kTextureStateWords);
}

TEST_CASE("state words: equal arrays emit nothing") {
    StateShadow shadow;
    Arrays game;
    CHECK(flush(shadow, game).empty());
}

TEST_CASE("state words: one differing render word is one run of one, and only once") {
    for (uint32_t index : {0u, 57u, 145u}) {
        CAPTURE(index);
        StateShadow shadow;
        Arrays game;
        game.render[index] = 0x1234 + index;
        const std::vector<Run> runs = flush(shadow, game);
        REQUIRE(runs.size() == 1);
        CHECK(runs[0].first == index);
        CHECK(runs[0].values == std::vector<uint32_t>{0x1234 + index});
        CHECK(flush(shadow, game).empty());
    }
}

TEST_CASE("state words: a texture word of stage 3, state 31 is word 273") {
    StateShadow shadow;
    Arrays game;
    game.texture[3 * 32 + 31] = 7;
    const std::vector<Run> runs = flush(shadow, game);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 273);
    CHECK(runs[0].values == std::vector<uint32_t>{7});
}

TEST_CASE("state words: neighbours make one run, a gap makes two") {
    StateShadow shadow;
    Arrays game;
    game.render[10] = 1;
    game.render[11] = 2;
    game.render[12] = 3;
    std::vector<Run> runs = flush(shadow, game);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 10);
    CHECK(runs[0].values == std::vector<uint32_t>{1, 2, 3});

    game.render[10] = 4;
    game.render[12] = 6;
    runs = flush(shadow, game);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].first == 10);
    CHECK(runs[0].values == std::vector<uint32_t>{4});
    CHECK(runs[1].first == 12);
    CHECK(runs[1].values == std::vector<uint32_t>{6});
}

TEST_CASE("state words: a run may cross lines but not from the render states into the texture states") {
    StateShadow shadow;
    Arrays game;
    for (uint32_t i = 14; i < 19; i++) game.render[i] = i;
    std::vector<Run> runs = flush(shadow, game);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 14);
    CHECK(runs[0].values.size() == 5);

    game.render[145] = 1;
    game.texture[0] = 2;   // word 146
    runs = flush(shadow, game);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].first == 145);
    CHECK(runs[0].values == std::vector<uint32_t>{1});
    CHECK(runs[1].first == 146);
    CHECK(runs[1].values == std::vector<uint32_t>{2});
}

TEST_CASE("state words: a word changed and changed back between two flushes emits nothing") {
    StateShadow shadow;
    Arrays game;
    game.render[30] = 5;
    CHECK(flush(shadow, game).size() == 1);
    game.render[30] = 9;
    game.render[30] = 5;
    CHECK(flush(shadow, game).empty());
}

TEST_CASE("state words: after assume a flush of the same arrays emits nothing") {
    StateShadow shadow;
    Arrays game;
    for (uint32_t i = 0; i < kStateWords; i++) word_at(game, i) = i * 3 + 1;
    shadow.assume(game.render, game.texture);
    CHECK(flush(shadow, game).empty());
}

// flush() looks at the marked words only: 2.2 KB compared before every draw were 1 ms of a crowded frame.
TEST_CASE("state words: a word without a mark is not looked at, one with a mark is") {
    StateShadow shadow;
    Arrays game;
    for (uint32_t i = 0; i < kStateWords; i++) word_at(game, i) = i + 100;
    shadow.assume(game.render, game.texture);
    game.render[17] = 1;
    game.render[145] = 2;
    game.texture[9] = 3;
    CHECK(flush(shadow, game, StateMarks::none()).empty());
    CHECK(flush(shadow, game, marked({16, 18, 144, 146 + 8, 146 + 10})).empty());
    std::vector<Run> runs = flush(shadow, game, marked({17}));
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 17);
    runs = flush(shadow, game, marked({145, 146 + 9}));
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].first == 145);
    CHECK(runs[1].first == 146 + 9);
    CHECK(flush(shadow, game).empty());
}

TEST_CASE("state words: by lines, the eight words around a mark are looked at, and no others") {
    StateShadow shadow;
    Arrays game;
    shadow.assume(game.render, game.texture);
    game.render[17] = 1;    // line 2
    game.render[145] = 2;   // line 18
    game.texture[9] = 3;    // line 1
    CHECK(flush(shadow, game, marked({8, 24, 146 + 16}), true).empty());
    std::vector<Run> runs = flush(shadow, game, marked({16}), true);
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 17);
    runs = flush(shadow, game, marked({144, 146 + 15}), true);
    REQUIRE(runs.size() == 2);
    CHECK(runs[0].first == 145);
    CHECK(runs[1].first == 146 + 9);
}

TEST_CASE("state words: a run over several marked words, and past them, is one run") {
    StateShadow shadow;
    Arrays game;
    for (uint32_t i = 6; i < 70; i++) game.render[i] = i;
    const std::vector<Run> runs = flush(shadow, game, marked({6, 7, 31, 32, 64}));
    REQUIRE(runs.size() == 1);
    CHECK(runs[0].first == 6);
    CHECK(runs[0].values.size() == 64);
}

TEST_CASE("state words: every run applied to a copy of the old arrays gives the new ones") {
    std::minstd_rand random(1);
    StateShadow shadow;
    Arrays game, device;
    for (int round = 0; round < 50; round++) {
        for (int change = 0; change < 6; change++) {
            const uint32_t at = random() % kStateWords;
            const uint32_t length = 1 + random() % 4;
            for (uint32_t i = at; i < at + length && i < kStateWords; i++) word_at(game, i) = random() % 3;
        }
        for (const Run& run : flush(shadow, game))
            apply_state_words(run.first, run.values.data(), static_cast<uint32_t>(run.values.size()), device.render,
                              device.texture);
        CHECK(memcmp(device.render, game.render, sizeof game.render) == 0);
        CHECK(memcmp(device.texture, game.texture, sizeof game.texture) == 0);
    }
}

TEST_CASE("state words: the runs of one flush, one after the other, are what flush() emits, and applied give the arrays") {
    std::minstd_rand random(2);
    StateShadow by_runs, by_words;
    Arrays game, device;
    for (int round = 0; round < 50; round++) {
        for (int change = 0; change < 6; change++) {
            const uint32_t at = random() % kStateWords;
            const uint32_t length = 1 + random() % 4;
            for (uint32_t i = at; i < at + length && i < kStateWords; i++) word_at(game, i) = random() % 3;
        }
        const bool by_lines = round % 2 != 0;
        std::vector<uint32_t> expected;
        uint32_t run_count = 0;
        for (const Run& run : flush(by_words, game, StateMarks{}, by_lines)) {
            run_count++;
            expected.push_back(run.first | static_cast<uint32_t>(run.values.size()) << 16);
            expected.insert(expected.end(), run.values.begin(), run.values.end());
        }
        StateMarks marks;
        uint32_t runs[kRunWords];
        uint32_t counted = 0;
        const uint32_t used = by_runs.flush_runs(game.render, game.texture, marks, runs, by_lines, &counted);
        CHECK(counted == run_count);   // the log line's words are then `used` less one a run
        CHECK(marks_are_clear(marks));
        CHECK(std::vector<uint32_t>(runs, runs + used) == expected);
        apply_state_runs(runs, used, device.render, device.texture);
        CHECK(memcmp(device.render, game.render, sizeof game.render) == 0);
        CHECK(memcmp(device.texture, game.texture, sizeof game.texture) == 0);
    }
}

TEST_CASE("state words: write_runs() writes what flush_runs() writes, over random writes and marks") {
    std::minstd_rand random(61);
    StateShadow by_flush, in_place;
    Arrays game;
    StateMarks flush_marks, place_marks;   // everything marked, as before the first flush
    const auto mark_both = [&](uint32_t word) {
        for (StateMarks* marks : {&flush_marks, &place_marks}) {
            uint32_t* array = word < kRenderStateWords ? marks->render : marks->texture;
            const uint32_t at = word < kRenderStateWords ? word : word - kRenderStateWords;
            array[at / kMarkBits] |= 1u << (at % kMarkBits);
        }
    };
    for (int round = 0; round < 20000; round++) {
        CAPTURE(round);
        // none or a few stretches, across mark words and across the two arrays; values from a small set, so that a
        // word is often written back to what was sent
        const int changes = static_cast<int>(random() % 6);
        for (int change = 0; change < changes; change++) {
            const uint32_t at = random() % kStateWords;
            const uint32_t length = random() % 8 == 0 ? 1 + random() % 70 : 1 + random() % 3;
            // one stretch in sixteen is written without its marks: a run that starts before it still takes it in
            const bool marked_write = random() % 16 != 0;
            for (uint32_t i = at; i < at + length && i < kStateWords; i++) {
                word_at(game, i) = random() % 3;
                if (marked_write) mark_both(i);
            }
        }
        if (random() % 4 == 0) mark_both(random() % kStateWords);   // a mark on a word that did not change
        if (round % 1000 == 999) flush_marks = place_marks = StateMarks{};   // an address taken
        uint32_t staged[kRunWords], written[kRunWords + 1];
        uint32_t staged_runs = 0, written_runs = 0;
        const uint32_t used =
            by_flush.flush_runs(game.render, game.texture, flush_marks, staged, false, &staged_runs);
        written[used < kRunWords ? used : kRunWords] = 0xABABABAB;
        const uint32_t* end = in_place.write_runs(game.render, game.texture, place_marks, written, written_runs);
        REQUIRE(end - written == static_cast<ptrdiff_t>(used));
        REQUIRE(written_runs == staged_runs);
        REQUIRE(std::vector<uint32_t>(written, written + used) == std::vector<uint32_t>(staged, staged + used));
        if (used < kRunWords) REQUIRE(written[used] == 0xABABABAB);   // nothing past the end
        REQUIRE(memcmp(&place_marks, &flush_marks, sizeof flush_marks) == 0);
    }
}

TEST_CASE("state words: no mark, no run") {
    StateShadow shadow;
    Arrays game;
    game.render[5] = 1;
    StateMarks marks = StateMarks::none();
    uint32_t runs[kRunWords];
    CHECK(shadow.flush_runs(game.render, game.texture, marks, runs, false) == 0);
}

TEST_CASE("records: every record has a header and a size that is a multiple of 4") {
    CHECK(static_cast<int>(RecordType::kRecordTypes) == 36);
    CHECK(sizeof(EndScene) == 4);   // nothing but the header
    CHECK(sizeof(StateWords) == 8);
}
