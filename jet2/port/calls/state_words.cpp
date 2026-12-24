#include "state_words.h"

#include "../device/prepare_parts.h"

namespace jet2::calls {

StateMarks state_marks;

void StateShadow::assume(const uint32_t* render, const uint32_t* texture) {
    memcpy(render_, render, kRenderStateWords * sizeof(uint32_t));
    memcpy(texture_, texture, kTextureStateWords * sizeof(uint32_t));
}

void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture) {
    uint32_t* words = first < kRenderStateWords ? render + first : texture + (first - kRenderStateWords);
    // a word at a time, as a run is short (a memcpy of it would be a call through an import stub)
    for (uint32_t i = 0; i < count; i++) words[i] = values[i];
    device::prepared_parts.words_changed(first, count);   // the parts of a draw that read them
}

void apply_state_runs(const uint32_t* runs, uint32_t used, uint32_t* render, uint32_t* texture) {
    for (uint32_t at = 0; at < used;) {
        const uint32_t first = runs[at] & 0xFFFF, count = runs[at] >> 16;
        apply_state_words(first, runs + at + 1, count, render, texture);
        at += 1 + count;
    }
}

}  // namespace jet2::calls
