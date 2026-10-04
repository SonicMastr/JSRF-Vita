#include "sdlgpu/texture_store.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

TextureStore::~TextureStore() {
    for (const auto& entry : textures_) SDL_ReleaseGPUTexture(device_, entry.second.texture);
}

bool TextureStore::create(const TextureCreate& create, std::string& err) {
    SDL_GPUTextureCreateInfo info{};
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = sdl_texture_format(create.desc.format);
    info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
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

void TextureStore::destroy(TextureId id) {
    const auto it = textures_.find(id);
    if (it == textures_.end()) return;
    SDL_ReleaseGPUTexture(device_, it->second.texture);
    textures_.erase(it);
}

}  // namespace rhi::detail
