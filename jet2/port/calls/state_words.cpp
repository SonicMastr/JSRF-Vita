#include "state_words.h"

namespace jet2::calls {

void StateShadow::assume(const uint32_t* render, const uint32_t* texture) {
    memcpy(render_, render, kRenderStateWords * sizeof(uint32_t));
    memcpy(texture_, texture, kTextureStateWords * sizeof(uint32_t));
}

void apply_state_words(uint32_t first, const uint32_t* values, uint32_t count, uint32_t* render, uint32_t* texture) {
    uint32_t* words = first < kRenderStateWords ? render + first : texture + (first - kRenderStateWords);
    memcpy(words, values, count * sizeof(uint32_t));
}

}  // namespace jet2::calls
