#include "sdlgpu/texture_store.h"

#include "sdlgpu/gpu_formats.h"
#include "sdlgpu/render_target.h"

namespace rhi::detail {

TextureStore::~TextureStore() {
    for (const auto& entry : textures_) SDL_ReleaseGPUTexture(device_, entry.second.texture);
    for (const Scratch& s : scratch_depths_) SDL_ReleaseGPUTexture(device_, s.depth);
}

bool TextureStore::create(const TextureCreate& create, std::string& err) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = sdl_texture_format(create.desc.format);
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    // Spec M8-D3: a color target is also sampled by later passes; a depth target only takes the device's depth format,
    // the back buffer's (render_target.h), so one set of pipelines serves every pass.
    if (create.desc.usage == TextureUsage::ColorTarget) info.usage |= SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    if (create.desc.usage == TextureUsage::DepthTarget) {
        info.format = choose_depth_format(device_);
        info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    }
    info.width = create.desc.width;
    info.height = create.desc.height;
    info.layer_count_or_depth = 1;
    info.num_levels = create.desc.mip_levels;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &info);
    if (!texture) {
        err = "SDL_CreateGPUTexture for texture " + std::to_string(create.id) + ": " + SDL_GetError();
        return false;
    }
    textures_[create.id] = Entry{texture, create.desc};
    return true;
}

SDL_GPUTexture* TextureStore::get(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? nullptr : it->second.texture;
}

const TextureDesc* TextureStore::desc(TextureId id) const {
    const auto it = textures_.find(id);
    return it == textures_.end() ? nullptr : &it->second.desc;
}

SDL_GPURenderPass* TextureStore::begin_target_pass(SDL_GPUCommandBuffer* cmd, const Target& target, const ClearOp& clear,
                                                   std::string& err) {
    Entry& color = textures_.at(target.color);   // the texture table has checked both ids (texture_table.h)
    SDL_GPUTexture* depth = nullptr;
    bool* depth_written = nullptr;
    if (target.depth != 0) {
        Entry& d = textures_.at(target.depth);
        depth = d.texture;
        depth_written = &d.written;
    } else {
        Scratch* scratch = nullptr;
        for (Scratch& s : scratch_depths_)
            if (s.width == color.desc.width && s.height == color.desc.height) scratch = &s;
        if (!scratch) {
            SDL_GPUTextureCreateInfo info{};
            info.type = SDL_GPU_TEXTURETYPE_2D;
            info.format = choose_depth_format(device_);
            info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
            info.width = color.desc.width;
            info.height = color.desc.height;
            info.layer_count_or_depth = 1;
            info.num_levels = 1;
            info.sample_count = SDL_GPU_SAMPLECOUNT_1;
            SDL_GPUTexture* texture = SDL_CreateGPUTexture(device_, &info);
            if (!texture) {
                err = std::string("SDL_CreateGPUTexture for a scratch depth target: ") + SDL_GetError();
                return nullptr;
            }
            scratch_depths_.push_back(Scratch{color.desc.width, color.desc.height, texture, false});
            scratch = &scratch_depths_.back();
        }
        depth = scratch->depth;
        depth_written = &scratch->written;
    }
    // Both start undefined: the first pass on either clears what it would keep. A color target and its depth are
    // written together, so one flag would do for a pair; separate flags also cover a depth shared by two targets.
    bool written = color.written && *depth_written;
    SDL_GPURenderPass* pass = begin_render_pass(cmd, color.texture, depth, clear, written);
    color.written = *depth_written = true;
    if (!pass) err = std::string("SDL_BeginGPURenderPass on texture ") + std::to_string(target.color) + ": " + SDL_GetError();
    return pass;
}

void TextureStore::destroy(TextureId id) {
    const auto it = textures_.find(id);
    if (it == textures_.end()) return;
    SDL_ReleaseGPUTexture(device_, it->second.texture);
    textures_.erase(it);
}

}  // namespace rhi::detail
