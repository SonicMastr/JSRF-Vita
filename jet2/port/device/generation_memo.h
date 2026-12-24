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
    uintptr_t base_ = 0;   // no resource's
    uint32_t announced_ = 0, generation_ = 0;
};

}  // namespace jet2::device
