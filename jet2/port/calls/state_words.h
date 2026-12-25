// The game's two state arrays, D3D__RenderState[146] and D3D__TextureState[4][32], as one index space of 274 words
// (spec M30-D4): the render states 0..145, then word 146 + stage * 32 + state. The game writes the arrays directly, so
// they cannot be recorded as calls: before a record that can draw, the game thread sends the words that differ.
#pragma once

#include <stdint.h>
#include <string.h>

#include "state_marks.h"

namespace jet2::calls {

// The most flush_runs() writes: every word once, each in a run of its own.
constexpr uint32_t kRunWords = 2 * kStateWords;
// A run whose first is kStateWords + stage is a texture to bind at that stage, its pointer in the run's words.
constexpr uint32_t kPointerWords = sizeof(void*) / sizeof(uint32_t);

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
    // What flush() would emit, written one run after the other into `runs` as the word first | count << 16 and then the
    // run's words, for one record of them all (StateRuns, records.h). Answers the words written; `runs` holds kRunWords.
    // `counted` gets the number of runs, so that the caller need not walk them again to count them.
    uint32_t flush_runs(const uint32_t* render, const uint32_t* texture, StateMarks& marks, uint32_t* runs,
                        bool by_lines, uint32_t* counted = nullptr) {
        // The mark words with a mark, found first: most draws have one or two, and a loop over all nine with its
        // bookkeeping was a third of the flush (CPU capture m336-street).
        uint32_t marked = 0;
        for (uint32_t i = 0; i < kRenderMarks; i++) marked |= static_cast<uint32_t>(marks.render[i] != 0) << i;
        for (uint32_t i = 0; i < kTextureMarks; i++)
            marked |= static_cast<uint32_t>(marks.texture[i] != 0) << (kRenderMarks + i);
        uint32_t used = 0, run_count = 0;
        const auto append = [&](uint32_t first, const uint32_t* values, uint32_t count) {
            run_count++;
            runs[used++] = first | count << 16;
            for (uint32_t i = 0; i < count; i++) runs[used++] = values[i];
        };
        for (; marked; marked &= marked - 1) {
            const uint32_t mark = static_cast<uint32_t>(__builtin_ctz(marked));
            if (mark < kRenderMarks) {
                take(marks.render, mark, render, render_, 0, kRenderStateWords, by_lines, append);
            } else {
                take(marks.texture, mark - kRenderMarks, texture, texture_, kRenderStateWords, kTextureStateWords,
                     by_lines, append);
            }
        }
        if (counted) *counted = run_count;
        return used;
    }
    // What flush_runs() writes, without by_lines, from `out` on (JET2_M61_FLUSH): answers the end of what it wrote and
    // adds the runs to `run_count`. `out` has room for kRunWords. Written for the record in the ring (engine.cpp):
    // inline, one pass (each word goes out as it is compared, and its run's first word is filled in after), no vector
    // registers and nothing on the stack. Out of line with its own register saves, and with the copy of each run made
    // by a vectorised loop with alias checks, the flush was 0.75 ms of a frame of 1168 draws (capture m3320-street).
    __attribute__((always_inline)) inline uint32_t* write_runs(const uint32_t* render, const uint32_t* texture,
                                                               StateMarks& marks, uint32_t* out,
                                                               uint32_t& run_count) {
        static_assert(sizeof(StateMarks) == (kRenderMarks + kTextureMarks) * sizeof(uint32_t),
                      "the render states' marks and then the texture states', nothing between");
        uint32_t* const mark_words = reinterpret_cast<uint32_t*>(&marks);
        // The mark words with a mark, as a bit each, in core registers: in NEON ones, as the compiler makes the same
        // loop of its own, moving the answer back stalls the Cortex-A9.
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
    // Each set bit of a byte of `bits` sets the byte's other seven: the marks of the lines of eight words.
    static uint32_t whole_lines(uint32_t bits) {
        bits |= bits >> 4;
        bits |= bits >> 2;
        bits |= bits >> 1;
        return (bits & 0x01010101u) * 0xFFu;
    }
    // The words of one mark word of an array and its shadow, `count` words from word `first` of the index space. A run
    // that goes past its mark leaves the shadow equal, so the marks it passed find nothing.
    template <typename Emit>
    void take(uint32_t* marks, uint32_t mark, const uint32_t* now, uint32_t* shadow, uint32_t first, uint32_t count,
              bool by_lines, Emit&& emit) {
        uint32_t bits = marks[mark];
        marks[mark] = 0;
        if (by_lines) bits = whole_lines(bits);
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
                      uint32_t count, bool by_lines, Emit&& emit) {
        for (uint32_t mark = 0; mark < mark_words; mark++) {
            if (marks[mark]) take(marks, mark, now, shadow, first, count, by_lines, emit);
        }
    }

    // each on a cache line of the Vita's
    alignas(32) uint32_t render_[kRenderStateWords] = {};
    alignas(32) uint32_t texture_[kTextureStateWords] = {};
};

// Stores a run of words into the device's arrays.
void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture);
// Stores the runs of flush_runs(), `used` words of them, and calls bind(stage, texture) for each run that is a texture.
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
