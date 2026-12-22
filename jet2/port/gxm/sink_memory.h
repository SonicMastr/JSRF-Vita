// The render thread's own GPU memory, beside the producer's frame slots: the white textures bound where a draw has
// none, the indices of its full-screen quads, and a per-frame scratch area for what only this thread writes (clear and
// blit vertices and uniforms, expanded line strips, uniform blocks that arrive short).
//
// One uncached, read-only mapped block. Three scratch areas, used frame by frame: frame N's is free again once frame
// N - 3 is complete, which the sink waits for before it starts frame N (gxm_sink.cpp present()).
#pragma once

#include <cstdint>
#include <string>

#include "gxm_calls.h"
#include "memory.h"

namespace jet2::gxm {

class SinkMemory {
public:
    static constexpr uint32_t kFrames = 3;
    static constexpr uint32_t kScratchBytes = 256u << 10;   // a frame

    explicit SinkMemory(jet2gxm::MemoryDevice& memory) : memory_(memory) {}
    ~SinkMemory();
    SinkMemory(const SinkMemory&) = delete;
    SinkMemory& operator=(const SinkMemory&) = delete;

    bool init(std::string& err);
    void begin_frame(uint32_t frame) {
        area_ = frame % kFrames;
        used_ = 0;
    }
    // Scratch of the current frame at a multiple of `alignment` (a power of two); null when it is used up.
    uint8_t* allocate(uint32_t bytes, uint32_t alignment);

    // 0, 1, 2, 3: a quad drawn as a triangle strip.
    const uint16_t* quad_indices() const { return quad_indices_; }
    const TextureWords& white_2d() const { return white_2d_; }
    const TextureWords& white_cube() const { return white_cube_; }

private:
    jet2gxm::MemoryDevice& memory_;
    jet2gxm::MemoryBlock block_;
    uint8_t* scratch_ = nullptr;
    const uint16_t* quad_indices_ = nullptr;
    TextureWords white_2d_{}, white_cube_{};
    uint32_t area_ = 0, used_ = 0;
};

}  // namespace jet2::gxm
