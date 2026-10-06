#pragma once
// The offscreen back buffer (plan ruling R2): a 640x480 RGBA8 colour texture and a depth-stencil texture of the same
// size. Each frame renders here; the backend then blits the colour texture to the window's swapchain image, and a
// probe downloads it (a swapchain image cannot be downloaded).
#include <SDL3/SDL_gpu.h>

#include <string>

#include "rhi/rhi.h"

namespace rhi::detail {

// D24S8 when the device supports it as a depth-stencil target (the Xbox's own format, spec M3b §4.2), else D32F-S8.
SDL_GPUTextureFormat choose_depth_format(SDL_GPUDevice* device);

// Begins a render pass on `color` and `depth` that clears what `clear` names and keeps (loads) the rest. SDL GPU clears
// only as a pass begins, so a Clear inside an rhi pass ends the render pass and calls this again. While an
// attachment's flag is false the pass clears what it would keep of that attachment, because a new texture's contents
// are undefined (SDL_CreateGPUTexture); it then sets both flags. Each attachment has its own flag, so a color target
// that already holds an image keeps it when it meets a new depth texture (spec M8-D3). The back buffer passes one
// flag for both.
SDL_GPURenderPass* begin_render_pass(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* color, SDL_GPUTexture* depth,
                                     const ClearOp& clear, bool& color_written, bool& depth_written);

class RenderTarget {
public:
    static constexpr uint32_t kWidth = 640;
    static constexpr uint32_t kHeight = 480;
    static constexpr SDL_GPUTextureFormat kColorFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

    explicit RenderTarget(SDL_GPUDevice* device) : device_(device) {}
    ~RenderTarget();
    RenderTarget(const RenderTarget&) = delete;
    RenderTarget& operator=(const RenderTarget&) = delete;

    bool create(std::string& err);
    SDL_GPUTexture* color() const { return color_; }
    SDL_GPUTextureFormat depth_format() const { return depth_format_; }

    // Begins a render pass on both textures that clears what `clear` names and keeps (loads) the rest. SDL GPU clears
    // only as a pass begins, so a Clear inside an rhi pass ends the render pass and calls this again. The first pass
    // ever clears everything it would keep, because a new texture's contents are undefined (SDL_CreateGPUTexture).
    SDL_GPURenderPass* begin(SDL_GPUCommandBuffer* cmd, const ClearOp& clear);

private:
    SDL_GPUDevice* device_;
    SDL_GPUTexture* color_ = nullptr;
    SDL_GPUTexture* depth_ = nullptr;
    SDL_GPUTextureFormat depth_format_ = SDL_GPU_TEXTUREFORMAT_INVALID;
    bool written_ = false;
};

}  // namespace rhi::detail
