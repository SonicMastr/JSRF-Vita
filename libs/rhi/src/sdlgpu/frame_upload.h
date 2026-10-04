#pragma once
// A frame's copy pass (spec M3b §4.2, plan ruling R3). The whole arena is copied once into one transfer buffer. From
// there the ranges draws read as vertices or indices go to one GPU buffer at their arena offsets, so it is the frame's
// vertex and index buffer (draws bind it at their ranges' offsets), and every texture level the frame updates goes
// only to its texture. It runs before the frame's render passes.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <vector>

#include "rhi/rhi.h"
#include "sdlgpu/texture_store.h"

namespace rhi::detail {

// The arena ranges `frame`'s draws read as vertices or indices, sorted by offset and merged where they overlap or are
// apart by no more than the arena's 4-byte alignment padding (FrameList::append). Texture bytes between them are left
// out: at the title's texture-load frame they are 11.9 MB of a 17.8 MB arena (facts §10.1).
std::vector<ArenaRange> vertex_index_runs(const FrameList& frame);

class FrameUpload {
public:
    // Both buffers start at this size, a power of two that holds the title's texture-load frame (a 17,826,268-byte
    // arena, facts §10.1), so they do not grow, and stall the render thread, at the title's first frame.
    static constexpr uint32_t kInitialCapacity = 32u << 20;

    explicit FrameUpload(SDL_GPUDevice* device) : device_(device) {}
    ~FrameUpload();
    FrameUpload(const FrameUpload&) = delete;
    FrameUpload& operator=(const FrameUpload&) = delete;

    // Records the copy pass into `cmd`. Every texture the frame updates must already be in `textures`. Nothing is
    // recorded for a frame with an empty arena (it then has no draws and no updates).
    // Creates the buffers at kInitialCapacity. The backend calls it once, at startup.
    bool initialize(std::string& err) { return reserve(kInitialCapacity, err); }
    bool record(SDL_GPUCommandBuffer* cmd, const FrameList& frame, const TextureStore& textures, std::string& err);
    // The GPU buffer holding the arena of the frame record() last handled.
    SDL_GPUBuffer* arena_buffer() const { return buffer_; }
    uint32_t capacity() const { return capacity_; }

private:
    bool reserve(uint32_t size, std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    SDL_GPUBuffer* buffer_ = nullptr;
    uint32_t capacity_ = 0;   // bytes in both
};

}  // namespace rhi::detail
