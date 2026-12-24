#include "state_words.h"

#include "../device/prepare_parts.h"

namespace jet2::calls {

StateMarks state_marks;
bool marks_only_changes = false;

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

}  // namespace jet2::calls
