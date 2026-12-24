// Which words of the game's two state arrays were written since they were last compared with what the device has
// (state_words.h; spec M30-D4).
//
// The game writes the arrays directly, about a hundred places in its code and the XDK's inline setters, and before each
// draw the words that differ are sent. Comparing both arrays whole read 2.2 KB a draw, which the draws between had
// pushed out of the 32 KB data cache: 1 ms of a crowded frame, nearly always to find nothing. So the arrays' names,
// where the game's code uses them, mean the classes below (state_names.h), and each write leaves a mark: a bit for the
// word (spec M33; a mark for eight words had every flush compare some forty words a draw for the few written).
//
// Game thread only, as the arrays are.
#pragma once

#include <stdint.h>

extern "C++" {   // d3d8.h, whose copy includes this, declares the arrays inside an extern "C" block
namespace jet2::calls {

constexpr uint32_t kRenderStateWords = 146, kTextureStateWords = 128, kStateWords = 274;

// A bit a word: word w of an array is bit w % 32 of mark w / 32. Mark words of the texture states are the stages.
constexpr uint32_t kMarkBits = 32;
constexpr uint32_t kRenderMarks = (kRenderStateWords + kMarkBits - 1) / kMarkBits;
constexpr uint32_t kTextureMarks = (kTextureStateWords + kMarkBits - 1) / kMarkBits;

struct StateMarks {
    // everything, until the first flush; the render states' last mark has bits past the array, which a flush passes over
    uint32_t render[kRenderMarks] = {~0u, ~0u, ~0u, ~0u, ~0u};
    uint32_t texture[kTextureMarks] = {~0u, ~0u, ~0u, ~0u};
    static StateMarks none() { return StateMarks{{}, {}}; }
};
extern StateMarks state_marks;   // state_words.cpp

// True: a write marks its word only when it changes it (JET2_M38_WRITE_COMPARE). A word that differs from what the
// device has was given another value since it was last sent, so it is marked either way; most writes before a draw say
// what the word says already, and each mark left cost the flush a compare (spec M38). The engine sets it; false until
// then, and again once it has stopped.
extern bool marks_only_changes;   // state_words.cpp

// An array's marks, all set: what may be written is not known.
template <uint32_t kMarks>
inline void mark_all(uint32_t (&marks)[kMarks]) {
    for (uint32_t& mark : marks) mark = ~0u;
}

// One word of an array. It reads as the word; writing it marks it; its address may be written through anywhere in the
// array (the game copies several words at once), so taking it marks every word.
template <typename Word, uint32_t kMarks>
class MarkedWord {
public:
    MarkedWord(Word* word, uint32_t (&marks)[kMarks], uint32_t index) : word_(word), marks_(marks), index_(index) {}
    MarkedWord(const MarkedWord&) = default;
    operator Word() const { return *word_; }
    MarkedWord& operator=(Word value) {
        if (*word_ == value && marks_only_changes) return *this;
        marks_[index_ / kMarkBits] |= 1u << (index_ % kMarkBits);
        *word_ = value;
        return *this;
    }
    MarkedWord& operator=(const MarkedWord& other) { return *this = static_cast<Word>(other); }
    Word* operator&() const {
        mark_all(marks_);
        return word_;
    }

private:
    Word* word_;
    uint32_t (&marks_)[kMarks];
    uint32_t index_;
};

// The index is a template parameter so that no index type prefers the built-in subscript of the converted pointer.
template <typename Word>
struct MarkedRenderStates {
    Word* words;
    template <typename Index>
    MarkedWord<Word, kRenderMarks> operator[](Index state) const {
        const uint32_t at = static_cast<uint32_t>(state);
        return {words + at, state_marks.render, at};
    }
    operator Word*() const {
        mark_all(state_marks.render);
        return words;
    }
};

template <typename Word>
struct MarkedTextureStage {
    Word* words;
    uint32_t first;   // the stage's first word in the array
    template <typename Index>
    MarkedWord<Word, kTextureMarks> operator[](Index state) const {
        const uint32_t at = static_cast<uint32_t>(state);
        return {words + at, state_marks.texture, first + at};
    }
    operator Word*() const {
        mark_all(state_marks.texture);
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
