// The memory the Recorder writes beside the ring, other than the frame slots (frame_slots.h): the staging blocks of
// texture and geometry data. The device provides them (renderer design 2.1); the tests fake them.
#pragma once

#include <cstdint>

namespace jet2::gxm {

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
    // Gives a block just allocated a second owner: it is freed when release has been called twice. False: this
    // allocator cannot, and the block stays with its one owner.
    virtual bool share(void* block) {
        (void)block;
        return false;
    }
};

}  // namespace jet2::gxm
