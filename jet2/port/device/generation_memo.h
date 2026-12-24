// A generation asked of the table (generations.h: two lines of memory) once for a run of draws of one base, as a
// stage's meshes share their vertex and index buffers. It is kept only while nothing was announced as written: every
// announcement goes through hooks.h (written, mission_loaded), which raises the generation first and then the count
// given here, so a count read as it was before means the generation was read with every announced write in it.
#pragma once

#include <stdint.h>

#include <atomic>

#include "generations.h"

namespace jet2::device {

class GenerationMemo {
public:
    uint32_t of(const Generations & generations, const std::atomic<uint32_t> & announced, uintptr_t base) {
        const uint32_t now = announced.load(std::memory_order_acquire);
        if (base != base_ || now != announced_) {
            generation_ = generations.of(base);
            base_ = base;
            announced_ = now;
        }
        return generation_;
    }

private:
    friend struct BufferGenerations;
    uint32_t relaxed(const Generations & generations, uint32_t now, uintptr_t base) {
        if (base != base_ || now != announced_) {
            generation_ = generations.of_relaxed(base);
            base_ = base;
            announced_ = now;
        }
        return generation_;
    }

    uintptr_t base_ = 0;   // no resource's
    uint32_t announced_ = 0, generation_ = 0;
};

// The generations of a draw's two buffers (JET2_M47_BARRIER): one acquire of the count and one fence after both, where
// the two calls of of() had up to eight barriers. On the Cortex-A9 every acquire load is a DMB, and a load after a DMB
// waits for the one before it, so the misses of the two tables came one after the other. The order kept is of()'s: the
// count first, the generations after it, and both before anything read behind the fence.
struct BufferGenerations {
    uint32_t index, vertex;   // index: 1 for a draw of no indices

    static BufferGenerations of(const Generations & generations, const std::atomic<uint32_t> & announced,
                                GenerationMemo & indices, bool indexed, uintptr_t index_base,
                                GenerationMemo & vertices, uintptr_t vertex_base) {
        const uint32_t now = announced.load(std::memory_order_acquire);
        const BufferGenerations both = { indexed ? indices.relaxed(generations, now, index_base) : 1,
                                         vertices.relaxed(generations, now, vertex_base) };
        std::atomic_thread_fence(std::memory_order_acquire);
        return both;
    }
};

}  // namespace jet2::device
