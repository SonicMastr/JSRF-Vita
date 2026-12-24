// The game's two state arrays, D3D__RenderState[146] and D3D__TextureState[4][32], as one index space of 274 words
// (spec M30-D4): the render states 0..145, then word 146 + stage * 32 + state. The game writes the arrays directly, so
// they cannot be recorded as calls: before a record that can draw, the game thread sends the words that differ.
#pragma once

#include <stdint.h>
#include <string.h>

#include "state_marks.h"

namespace jet2::calls {

// The words of the game's arrays against a shadow of what the device's arrays hold, or will hold once every record has
// been played. Game thread only.
class StateShadow {
public:
    // Calls emit(first, values, count) for each run of words that differ from a marked word on, lowest first, makes the
    // shadow equal there and clears the marks. A run is consecutive differing words and does not cross from the render
    // states into the texture states. It runs before every draw: a word nobody wrote is not looked at. `by_lines` looks
    // at the eight words around each mark as well, which is how the arrays were compared before marks were a word's
    // (JET2_M33_STATE_WORDS=0, engine.cpp).
    template <typename Emit>
    void flush(const uint32_t* render, const uint32_t* texture, StateMarks& marks, Emit&& emit, bool by_lines = false) {
        flush_marked(marks.render, kRenderMarks, render, render_, 0, kRenderStateWords, by_lines, emit);
        flush_marked(marks.texture, kTextureMarks, texture, texture_, kRenderStateWords, kTextureStateWords, by_lines,
                     emit);
    }
    // The shadow is these words now; nothing is emitted.
    void assume(const uint32_t* render, const uint32_t* texture);

private:
    // Each set bit of a byte of `bits` sets the byte's other seven: the marks of the lines of eight words.
    static uint32_t whole_lines(uint32_t bits) {
        bits |= bits >> 4;
        bits |= bits >> 2;
        bits |= bits >> 1;
        return (bits & 0x01010101u) * 0xFFu;
    }
    // The marked words of one array and its shadow, `count` words from word `first` of the index space. A run that goes
    // past its mark leaves the shadow equal, so the marks it passed find nothing.
    template <typename Emit>
    void flush_marked(uint32_t* marks, uint32_t mark_words, const uint32_t* now, uint32_t* shadow, uint32_t first,
                      uint32_t count, bool by_lines, Emit&& emit) {
        for (uint32_t mark = 0; mark < mark_words; mark++) {
            uint32_t bits = marks[mark];
            if (!bits) continue;
            marks[mark] = 0;
            if (by_lines) bits = whole_lines(bits);
            do {
                const uint32_t at = mark * kMarkBits + static_cast<uint32_t>(__builtin_ctz(bits));
                bits &= bits - 1;
                if (at >= count || now[at] == shadow[at]) continue;
                uint32_t end = at;
                do {
                    shadow[end] = now[end];
                    end++;
                } while (end < count && now[end] != shadow[end]);
                emit(first + at, now + at, end - at);
            } while (bits);
        }
    }

    // each on a cache line of the Vita's
    alignas(32) uint32_t render_[kRenderStateWords] = {};
    alignas(32) uint32_t texture_[kTextureStateWords] = {};
};

// Stores a run of words into the device's arrays.
void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture);

}  // namespace jet2::calls
