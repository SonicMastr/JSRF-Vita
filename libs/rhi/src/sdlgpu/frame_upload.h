#pragma once
// A frame's copy pass (spec M3b §4.2, plan ruling R3). The whole arena goes up once, through one transfer buffer, into
// one GPU buffer that is the frame's vertex and index buffer (draws bind it at their ranges' offsets), and every
// texture level the frame updates is copied from the same transfer buffer. It runs before the frame's render passes.
#include <SDL3/SDL_gpu.h>

#include <string>

#include "rhi/rhi.h"
#include "sdlgpu/texture_store.h"

namespace rhi::detail {

class FrameUpload {
public:
    explicit FrameUpload(SDL_GPUDevice* device) : device_(device) {}
    ~FrameUpload();
    FrameUpload(const FrameUpload&) = delete;
    FrameUpload& operator=(const FrameUpload&) = delete;

    // Records the copy pass into `cmd`. Every texture the frame updates must already be in `textures`. Nothing is
    // recorded for a frame with an empty arena (it then has no draws and no updates).
    bool record(SDL_GPUCommandBuffer* cmd, const FrameList& frame, const TextureStore& textures, std::string& err);
    // The GPU buffer holding the arena of the frame record() last handled.
    SDL_GPUBuffer* arena_buffer() const { return buffer_; }

private:
    bool reserve(uint32_t size, std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUTransferBuffer* transfer_ = nullptr;
    SDL_GPUBuffer* buffer_ = nullptr;
    uint32_t capacity_ = 0;   // bytes in both
};

}  // namespace rhi::detail
