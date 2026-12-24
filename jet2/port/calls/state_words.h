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
    // Calls emit(first, values, count) for each run of words that differ in the marked lines, lowest first, makes the
    // shadow equal there and clears the marks. A run is consecutive differing words and does not cross from the render
    // states into the texture states. It runs before every draw: a line that nobody wrote is not looked at.
    template <typename Emit>
    void flush(const uint32_t* render, const uint32_t* texture, StateMarks& marks, Emit&& emit) {
        if (marks.render) flush_lines(marks.render, render, render_, 0, kRenderStateWords, emit);
        if (marks.texture) flush_lines(marks.texture, texture, texture_, kRenderStateWords, kTextureStateWords, emit);
        marks = StateMarks{0, 0};
    }
    // The shadow is these words now; nothing is emitted.
    void assume(const uint32_t* render, const uint32_t* texture);

private:
    // The marked lines of one array and its shadow, `count` words from word `first` of the index space.
    template <typename Emit>
    void flush_lines(uint32_t lines, const uint32_t* now, uint32_t* shadow, uint32_t first, uint32_t count,
                     Emit&& emit) {
        uint32_t at = 0;
        for (; lines; lines &= lines - 1) {
            const uint32_t line = static_cast<uint32_t>(__builtin_ctz(lines)) * kLineWords;
            const uint32_t stop = line + kLineWords < count ? line + kLineWords : count;
            if (at < line) at = line;   // else a run of the line before went into this one
            while (at < stop) {
                if (now[at] == shadow[at]) {
                    at++;
                    continue;
                }
                uint32_t end = at;
                for (; end < count && now[end] != shadow[end]; end++) shadow[end] = now[end];
                emit(first + at, now + at, end - at);
                at = end;
            }
        }
    }

    // each on a cache line of the Vita's
    alignas(32) uint32_t render_[kRenderStateWords] = {};
    alignas(32) uint32_t texture_[kTextureStateWords] = {};
};

// Stores a run of words into the device's arrays.
void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture);

}  // namespace jet2::calls
