#include "sdlgpu/render_target.h"

namespace rhi::detail {

SDL_GPUTextureFormat choose_depth_format(SDL_GPUDevice* device) {
    if (SDL_GPUTextureSupportsFormat(device, SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT, SDL_GPU_TEXTURETYPE_2D,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET))
        return SDL_GPU_TEXTUREFORMAT_D24_UNORM_S8_UINT;
    return SDL_GPU_TEXTUREFORMAT_D32_FLOAT_S8_UINT;
}

RenderTarget::~RenderTarget() {
    if (color_) SDL_ReleaseGPUTexture(device_, color_);
    if (depth_) SDL_ReleaseGPUTexture(device_, depth_);
}

bool RenderTarget::create(std::string& err) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.width = kWidth;
    info.height = kHeight;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    info.format = kColorFormat;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER;   // SAMPLER: a blit source
    color_ = SDL_CreateGPUTexture(device_, &info);
    depth_format_ = choose_depth_format(device_);
    info.format = depth_format_;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    depth_ = SDL_CreateGPUTexture(device_, &info);
    if (!color_ || !depth_) {
        err = std::string("cannot create the 640x480 back buffer: ") + SDL_GetError();
        return false;
    }
    return true;
}

SDL_GPURenderPass* RenderTarget::begin(SDL_GPUCommandBuffer* cmd, const ClearOp& clear) {
    return begin_render_pass(cmd, color_, depth_, clear, written_, written_);
}

SDL_GPURenderPass* begin_render_pass(SDL_GPUCommandBuffer* cmd, SDL_GPUTexture* color_texture,
                                     SDL_GPUTexture* depth_texture, const ClearOp& clear, bool& color_written,
                                     bool& depth_written) {
    // Nothing to keep yet: what the first pass would load is cleared to opaque black, depth 1 and stencil 0.
    ClearOp what = clear;
    if (!color_written && !what.color) {
        what.color = true;
        what.rgba[0] = what.rgba[1] = what.rgba[2] = 0.0f;
        what.rgba[3] = 1.0f;
    }
    if (!depth_written) {
        if (!what.depth) {
            what.depth = true;
            what.z = 1.0f;
        }
        if (!what.stencil) {
            what.stencil = true;
            what.s = 0;
        }
    }
    color_written = true;
    depth_written = true;
    SDL_GPUColorTargetInfo color{};
    color.texture = color_texture;
    color.load_op = what.color ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    color.store_op = SDL_GPU_STOREOP_STORE;
    color.clear_color = SDL_FColor{what.rgba[0], what.rgba[1], what.rgba[2], what.rgba[3]};
    SDL_GPUDepthStencilTargetInfo depth{};
    depth.texture = depth_texture;
    depth.load_op = what.depth ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    depth.store_op = SDL_GPU_STOREOP_STORE;
    depth.clear_depth = what.z;
    depth.stencil_load_op = what.stencil ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    depth.stencil_store_op = SDL_GPU_STOREOP_STORE;
    depth.clear_stencil = what.s;
    return SDL_BeginGPURenderPass(cmd, &color, 1, &depth);
}

}  // namespace rhi::detail
