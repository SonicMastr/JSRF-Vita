// Which lines of the game's two state arrays were written since they were last compared with what the device has
// (state_words.h; spec M30-D4).
//
// The game writes the arrays directly, about a hundred places in its code and the XDK's inline setters, and before each
// draw the words that differ are sent. Comparing both arrays whole read 2.2 KB a draw, which the draws between had
// pushed out of the 32 KB data cache: 1 ms of a crowded frame, nearly always to find nothing. So the arrays' names,
// where the game's code uses them, mean the classes below (state_names.h), and each write leaves a mark.
//
// Game thread only, as the arrays are.
#pragma once

#include <stdint.h>

extern "C++" {   // d3d8.h, whose copy includes this, declares the arrays inside an extern "C" block
namespace jet2::calls {

constexpr uint32_t kRenderStateWords = 146, kTextureStateWords = 128, kStateWords = 274;

// A mark stands for eight words.
constexpr uint32_t kLineWords = 8;
constexpr uint32_t kAllRenderLines = (1u << ((kRenderStateWords + kLineWords - 1) / kLineWords)) - 1;
constexpr uint32_t kAllTextureLines = (1u << ((kTextureStateWords + kLineWords - 1) / kLineWords)) - 1;

struct StateMarks {
    uint32_t render = kAllRenderLines, texture = kAllTextureLines;   // everything, until the first flush
};
extern StateMarks state_marks;   // state_words.cpp

// One word of an array. It reads as the word; writing it marks its line; its address may be written through anywhere
// in the array (the game copies several words at once), so taking it marks every line.
template <typename Word>
class MarkedWord {
public:
    MarkedWord(Word* word, uint32_t* marks, uint32_t line, uint32_t all)
        : word_(word), marks_(marks), line_(line), all_(all) {}
    MarkedWord(const MarkedWord&) = default;
    operator Word() const { return *word_; }
    MarkedWord& operator=(Word value) {
        *marks_ |= 1u << line_;
        *word_ = value;
        return *this;
    }
    MarkedWord& operator=(const MarkedWord& other) { return *this = static_cast<Word>(other); }
    Word* operator&() const {
        *marks_ |= all_;
        return word_;
    }

private:
    Word* word_;
    uint32_t* marks_;
    uint32_t line_, all_;
};

// The index is a template parameter so that no index type prefers the built-in subscript of the converted pointer.
template <typename Word>
struct MarkedRenderStates {
    Word* words;
    template <typename Index>
    MarkedWord<Word> operator[](Index state) const {
        const uint32_t at = static_cast<uint32_t>(state);
        return {words + at, &state_marks.render, at / kLineWords, kAllRenderLines};
    }
    operator Word*() const {
        state_marks.render = kAllRenderLines;
        return words;
    }
};

template <typename Word>
struct MarkedTextureStage {
    Word* words;
    uint32_t first;   // the stage's first word in the array
    template <typename Index>
    MarkedWord<Word> operator[](Index state) const {
        const uint32_t at = static_cast<uint32_t>(state);
        return {words + at, &state_marks.texture, (first + at) / kLineWords, kAllTextureLines};
    }
    operator Word*() const {
        state_marks.texture = kAllTextureLines;
        return words;
    }
};

template <typename Word>
struct MarkedTextureStates {
    Word (*stages)[32];
    template <typename Index>
    MarkedTextureStage<Word> operator[](Index stage) const {
        const uint32_t at = static_cast<uint32_t>(stage);
        return {stages[at], at * 32};
    }
};

template <typename Word, uint32_t kWords>
MarkedRenderStates<Word> marked_render_states(Word (&words)[kWords]) {
    return {words};
}
template <typename Word, uint32_t kStages>
MarkedTextureStates<Word> marked_texture_states(Word (&stages)[kStages][32]) {
    return {stages};
}

}  // namespace jet2::calls
}  // extern "C++"
