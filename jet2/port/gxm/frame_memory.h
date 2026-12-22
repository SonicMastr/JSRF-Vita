// The memory the Recorder writes beside the ring. The device provides both (renderer design 2.1); the tests fake them.
#pragma once

#include <cstdint>

namespace jet2::gxm {

// The GPU-mapped frame slots (uncached on the Vita; design: three of them), which hold each frame's vertices, indices
// and uniform blocks. Producer's thread.
class FrameSlots {
public:
    virtual ~FrameSlots() = default;
    // Frame `frame` (counted from 0, one a Present) is about to allocate: take its slot, first waiting until the GPU is
    // done with what an earlier frame left in it (its fragment notification, SDK reference, Graphics Internals Guide
    // 3.7). Called once a frame, before its first allocate; not at all for a frame that allocates nothing.
    virtual void begin(uint32_t frame) = 0;
    // Bytes of the current slot, at a multiple of `alignment` (a power of two), which the GPU reads at the same
    // address. Null when the slot is full. Must not wait for the render thread.
    virtual void* allocate(uint32_t bytes, uint32_t alignment) = 0;
};

// Ordinary (cached) memory for what is copied to the GPU once: texture and geometry data on their way to the render
// thread and the workers.
class Staging {
public:
    virtual ~Staging() = default;
    // Producer's thread. At least 4-byte aligned; null when there is none. May wait only for releases of blocks whose
    // records are already written (the Recorder wakes the consumer after each).
    virtual void* allocate(uint32_t bytes) = 0;
    // Any thread, once the block has been read.
    virtual void release(void* block) = 0;
};

}  // namespace jet2::gxm
