#include "buffers.h"

namespace jet2::calls {

ab::Switch facts_table_switch("JET2_M33_FACTS_TABLE");

void VertexBuffers::bound_above_stream_0(BufferFacts& facts) {
    facts.shared = true;
    facts.dynamic = false;
}

void VertexBuffers::forget(uint32_t data) {
    recent_.forget(slot_of(data, kRecentBits));   // whichever table was asked, or both in turn
    recent_.forget(slot_of(data, kSmallBits));
    by_data_.erase(data);
}

void VertexBuffers::clear() {
    recent_.forget();
    by_data_.clear();
    frame_ = 0;
}

bool VertexBuffers::lock_needs_no_wait(BufferFacts& facts, bool own_memory) {
    facts.locked_frame = frame_;
    return facts.dynamic || (own_memory && !facts.drawn && !facts.shared);
}

void VertexBuffers::locked_after_wait(BufferFacts& facts) {
    facts.locked_frame = frame_;
    if (facts.drawn && !facts.shared) facts.dynamic = true;
}

bool VertexBuffers::draw_is_copied(BufferFacts& facts) {
    // unsigned difference: the frame counter may wrap
    if (facts.dynamic && frame_ - facts.locked_frame >= kDynamicIdleFrames) facts.dynamic = false;
    if (!facts.dynamic) facts.drawn = true;
    return facts.dynamic;
}

}  // namespace jet2::calls
