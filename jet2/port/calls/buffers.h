// What the game thread knows of each vertex buffer (spec M30-D13): which of them the game writes again after a draw has
// used them. A lock of such a buffer answers without a wait, and the draws from it carry a copy of their vertices.
// Only the game thread uses the table.
#pragma once

#include <stdint.h>

#include <unordered_map>

#include "../device/recent.h"
#include "../profile/ab_switch.h"

namespace jet2::calls {

// What the game thread knows of a vertex buffer (spec M30-D13).
struct BufferFacts {
    bool drawn = false;        // a recorded draw named it as stream 0
    bool dynamic = false;      // the game locked it again after a draw: its draws carry their bytes
    bool shared = false;       // it was bound to a stream above 0 once: never dynamic, since only stream 0 is copied
    uint32_t locked_frame = 0; // the frame of its last lock
};

constexpr uint32_t kDynamicIdleFrames = 120;   // a dynamic buffer not locked for this long is static again

extern ab::Switch facts_table_switch;   // JET2_M33_FACTS_TABLE: the size of the recent buffers' table (below)

class VertexBuffers {
public:
    // By the buffer's memory (its header's Data), so that two headers over the same memory share their facts.
    // Never null; the pointer stays valid until forget() of the same memory.
    BufferFacts* facts(uint32_t data) { return &recent_.of(by_data_, data, slot_of(data, table_bits())); }
    void forget(uint32_t data);                            // the buffer's last reference went
    void bound_above_stream_0(BufferFacts& facts);         // shared from now on, and no longer dynamic
    void clear();

    void next_frame() { frame_++; }
    uint32_t frame() const { return frame_; }

    // At a lock: true when the game gets its pointer without a wait. Either the buffer is dynamic, or it owns its memory
    // and no recorded draw has named it, so nothing that is still to be played reads what the game is about to write (an
    // effect that locks its buffer every frame and has no vertices to draw). Memory that several headers may share
    // (own_memory false) can be read through another of them. When false, the caller waits, then calls
    // locked_after_wait().
    bool lock_needs_no_wait(BufferFacts& facts, bool own_memory);
    void locked_after_wait(BufferFacts& facts);   // drawn and not shared: dynamic from now on

    // At a draw from this buffer as stream 0: true when the draw carries its bytes. A dynamic buffer idle for
    // kDynamicIdleFrames becomes static here; a buffer that is not dynamic is marked drawn.
    bool draw_is_copied(BufferFacts& facts);

private:
    // Every draw binds a buffer and asks for its facts: the recent ones are found without the map's division. A stage
    // has some hundred buffers, which 512 slots mostly evicted from each other (spec M33, CPU capture m336-street):
    // 4096 slots, or the 512 with JET2_M33_FACTS_TABLE=0.
    static constexpr unsigned kRecentBits = 12, kSmallBits = 9, kRecent = 1u << kRecentBits;
    static uint32_t slot_of(uint32_t data, unsigned bits) {
        return (data * 0x9E3779B1u) >> (32 - bits);   // 2^32 / phi: the top bits mix all
    }
    static unsigned table_bits() { return facts_table_switch.on() ? kRecentBits : kSmallBits; }

    std::unordered_map<uint32_t, BufferFacts> by_data_;   // node-based: a pointer to facts survives other changes
    device::Recent<std::unordered_map<uint32_t, BufferFacts>, kRecent> recent_;
    uint32_t frame_ = 0;
};

}  // namespace jet2::calls
