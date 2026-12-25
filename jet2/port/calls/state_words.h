// The game's two state arrays, D3D__RenderState[146] and D3D__TextureState[4][32], as one index space of 274 words
// (spec M30-D4): the render states 0..145, then word 146 + stage * 32 + state. The game writes the arrays directly, so
// they cannot be recorded as calls: before a record that can draw, the game thread sends the words that differ.
#pragma once

#include <stdint.h>
#include <string.h>

#include "state_marks.h"

namespace jet2::calls {

// The most write_runs() writes: every word once, each in a run of its own.
constexpr uint32_t kRunWords = 2 * kStateWords;
// A run whose first is kStateWords + stage is a texture to bind at that stage, its pointer in the run's words.
constexpr uint32_t kPointerWords = sizeof(void*) / sizeof(uint32_t);

// The words of the game's arrays against a shadow of what the device's arrays hold, or will hold once every record has
// been played. Game thread only.
class StateShadow {
public:
    // Calls emit(first, values, count) for each run of words that differ from a marked word on, lowest first, makes the
    // shadow equal there and clears the marks. A run is consecutive differing words and does not cross from the render
    // states into the texture states. A word nobody wrote is not looked at. For what is not a draw's: check mode's look
    // at every word and the device's initial state.
    template <typename Emit>
    void flush(const uint32_t* render, const uint32_t* texture, StateMarks& marks, Emit&& emit) {
        flush_marked(marks.render, kRenderMarks, render, render_, 0, kRenderStateWords, emit);
        flush_marked(marks.texture, kTextureMarks, texture, texture_, kRenderStateWords, kTextureStateWords, emit);
    }
    // The same runs for a draw, written from `out` on, each as the word first | count << 16 and then the run's words, for
    // one record of them all (StateRuns, records.h). Answers the end of what it wrote and adds the runs to `run_count`.
    // `out` has room for kRunWords. It runs before every draw, written for the record where it lies in the ring
    // (engine.cpp): inline, one pass (each word goes out as it is compared, and its run's first word is filled in after),
    // no vector registers and nothing on the stack. A flush with register saves of its own that copied each run with a
    // vectorised loop with alias checks cost 0.75 ms of a frame of 1168 draws.
    __attribute__((always_inline)) inline uint32_t* write_runs(const uint32_t* render, const uint32_t* texture,
                                                               StateMarks& marks, uint32_t* out,
                                                               uint32_t& run_count) {
        static_assert(sizeof(StateMarks) == (kRenderMarks + kTextureMarks) * sizeof(uint32_t),
                      "the render states' marks and then the texture states', nothing between");
        uint32_t* const mark_words = reinterpret_cast<uint32_t*>(&marks);
        // The mark words with a mark, as a bit each (most draws have one or two of the nine), in core registers: in NEON
        // ones, as the compiler makes the same loop of its own, moving the answer back stalls the Cortex-A9.
        uint32_t marked = 0;
        for (uint32_t i = 0; i < kRenderMarks + kTextureMarks; i++) {
            uint32_t word = mark_words[i];
            asm("" : "+r"(word));
            if (word) marked |= 1u << i;
        }
        for (; marked; marked &= marked - 1) {
            const uint32_t mark = static_cast<uint32_t>(__builtin_ctz(marked));
            // where this mark word's array, its shadow and its place in the index space are, and how many words are
            // left of the array from there on: a run may pass the mark word's end but not the array's
            const uint32_t* now;
            uint32_t* shadow;
            uint32_t first, room;
            if (mark < kRenderMarks) {
                first = mark * kMarkBits;
                now = render + first;
                shadow = render_ + first;
                room = kRenderStateWords - first;
            } else {
                const uint32_t at = (mark - kRenderMarks) * kMarkBits;
                first = kRenderStateWords + at;
                now = texture + at;
                shadow = texture_ + at;
                room = kTextureStateWords - at;
            }
            uint32_t bits = mark_words[mark];
            mark_words[mark] = 0;
            if (room < kMarkBits) bits &= (1u << room) - 1;   // the render states' last mark word has bits past them
            while (bits) {
                const uint32_t at = static_cast<uint32_t>(__builtin_ctz(bits));
                bits &= bits - 1;
                uint32_t value = now[at];
                if (value == shadow[at]) continue;
                uint32_t* const head = out++;
                uint32_t end = at;
                for (;;) {
                    shadow[end] = value;
                    *out++ = value;
                    if (++end == room) break;
                    value = now[end];
                    if (value == shadow[end]) break;
                }
                *head = (first + at) | (end - at) << 16;
                run_count++;
                bits = end < kMarkBits ? bits & (~0u << end) : 0;   // the run's own marks have nothing left to say
            }
        }
        return out;
    }
    // The shadow is these words now; nothing is emitted.
    void assume(const uint32_t* render, const uint32_t* texture);

private:
    // The words of one mark word of an array and its shadow, `count` words from word `first` of the index space. A run
    // that goes past its mark leaves the shadow equal, so the marks it passed find nothing.
    template <typename Emit>
    void take(uint32_t* marks, uint32_t mark, const uint32_t* now, uint32_t* shadow, uint32_t first, uint32_t count,
              Emit&& emit) {
        uint32_t bits = marks[mark];
        marks[mark] = 0;
        while (bits) {
            const uint32_t at = mark * kMarkBits + static_cast<uint32_t>(__builtin_ctz(bits));
            bits &= bits - 1;
            if (at >= count || now[at] == shadow[at]) continue;
            uint32_t end = at;
            do {
                shadow[end] = now[end];
                end++;
            } while (end < count && now[end] != shadow[end]);
            emit(first + at, now + at, end - at);
        }
    }
    template <typename Emit>
    void flush_marked(uint32_t* marks, uint32_t mark_words, const uint32_t* now, uint32_t* shadow, uint32_t first,
                      uint32_t count, Emit&& emit) {
        for (uint32_t mark = 0; mark < mark_words; mark++) {
            if (marks[mark]) take(marks, mark, now, shadow, first, count, emit);
        }
    }

    // each on a cache line of the Vita's
    alignas(32) uint32_t render_[kRenderStateWords] = {};
    alignas(32) uint32_t texture_[kTextureStateWords] = {};
};

// Stores a run of words into the device's arrays.
void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture);
// Stores the runs of write_runs(), `used` words of them, and calls bind(stage, texture) for each run that is a texture.
template <class Bind>
void apply_state_runs(const uint32_t* runs, uint32_t used, uint32_t* render, uint32_t* texture, Bind&& bind) {
    for (uint32_t at = 0; at < used;) {
        const uint32_t first = runs[at] & 0xFFFF, count = runs[at] >> 16;
        if (first < kStateWords) {
            apply_state_words(first, runs + at + 1, count, render, texture);
        } else {
            void* bound;
            memcpy(&bound, runs + at + 1, sizeof bound);
            bind(first - kStateWords, bound);
        }
        at += 1 + count;
    }
}
inline void apply_state_runs(const uint32_t* runs, uint32_t used, uint32_t* render, uint32_t* texture) {
    apply_state_runs(runs, used, render, texture, [](uint32_t, void*) {});
}

}  // namespace jet2::calls
