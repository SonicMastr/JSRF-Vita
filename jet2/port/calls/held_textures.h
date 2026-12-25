// The textures the game thread holds back until a draw (spec M33). SetTexture only stores (recorded_state.h) and only
// draws read what it stored, so the call writes the game thread's copy, and before a draw the stages that differ from
// what was last recorded go into the record of the draw's state words (StateRuns, records.h). Whatever waits for the
// device binds them first (engine.cpp).
#pragma once

#include <stdint.h>

namespace jet2::calls {

class HeldTextures {
public:
    static constexpr uint32_t kStages = 4;   // Jet2's s_textures

    void hold(uint32_t stage, void* texture) {
        said_[stage] = texture;
        pending_ |= 1u << stage;
    }
    // The stage was recorded another way: what is held for it is not to come after.
    void drop(uint32_t stage) {
        if (stage < kStages) pending_ &= ~(1u << stage);
    }
    bool pending() const { return pending_ != 0; }
    // emit(stage, texture) for each held stage, lowest first; nothing is held after.
    // Inline: a draw's record is written around it (engine.cpp).
    template <class Emit>
    __attribute__((always_inline)) void flush(Emit&& emit) {
        for (; pending_; pending_ &= pending_ - 1) {
            const uint32_t stage = static_cast<uint32_t>(__builtin_ctz(pending_));
            emit(stage, said_[stage]);
        }
    }
    void forget() { pending_ = 0; }

private:
    void* said_[kStages] = {};
    uint32_t pending_ = 0;
};

}  // namespace jet2::calls
