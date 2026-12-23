// The game's two state arrays, D3D__RenderState[146] and D3D__TextureState[4][32], as one index space of 274 words
// (spec M30-D4): the render states 0..145, then word 146 + stage * 32 + state. The game writes the arrays directly, so
// they cannot be recorded as calls: before a record that can draw, the game thread sends the words that differ.
#pragma once

#include <stdint.h>
#include <string.h>

#include "../device/compare.h"

namespace jet2::calls {

constexpr uint32_t kRenderStateWords = 146, kTextureStateWords = 128, kStateWords = 274;

// The words of the game's arrays against a shadow of what the device's arrays hold, or will hold once every record has
// been played. Game thread only.
class StateShadow {
public:
    // Calls emit(first, values, count) for each run of words that differ, lowest first, and makes the shadow equal.
    // A run is consecutive differing words and does not cross from the render states into the texture states.
    // It runs before every draw and almost always finds nothing, so each array is first compared whole, in one pass with
    // no branch inside it, and only an array that differs is walked block by block (spec M30-D17).
    template <typename Emit>
    void flush(const uint32_t* render, const uint32_t* texture, Emit&& emit) {
        const bool render_differs = device::aligned_words_differ(render, render_, kRenderStateWords);
        const bool texture_differs = device::aligned_words_differ(texture, texture_, kTextureStateWords);
        if (render_differs) flush_array(render, render_, 0, kRenderStateWords, emit);
        if (texture_differs) flush_array(texture, texture_, kRenderStateWords, kTextureStateWords, emit);
    }
    // The shadow is these words now; nothing is emitted.
    void assume(const uint32_t* render, const uint32_t* texture);

private:
    static constexpr uint32_t kBlockWords = 16;

    // One array and its shadow, `count` words from word `first` of the index space. The arrays are mostly equal, so
    // 16 words are compared at a time (NEON on the Vita), and single words are looked at only where a block differs.
    template <typename Emit>
    void flush_array(const uint32_t* now, uint32_t* shadow, uint32_t first, uint32_t count, Emit&& emit) {
        uint32_t at = 0;
        while (at < count) {
            const uint32_t block = count - at < kBlockWords ? count - at : kBlockWords;
            if (!device::words_differ(now + at, shadow + at, block * sizeof(uint32_t))) {
                at += block;
                continue;
            }
            while (now[at] == shadow[at]) at++;   // the block differs, so this stops inside it
            uint32_t end = at + 1;
            while (end < count && now[end] != shadow[end]) end++;
            emit(first + at, now + at, end - at);
            memcpy(shadow + at, now + at, (end - at) * sizeof(uint32_t));
            at = end;
        }
    }

    // Each shadow starts on a cache line of the Vita's (32 bytes), and so on a multiple of 16 bytes as the game's
    // arrays do (host/globals.cpp): the whole-array compare is the aligned one (device/compare.h).
    alignas(32) uint32_t render_[kRenderStateWords] = {};
    alignas(32) uint32_t texture_[kTextureStateWords] = {};
};

// Stores a run of words into the device's arrays.
void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture);

}  // namespace jet2::calls
