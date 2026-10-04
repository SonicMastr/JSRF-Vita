#include "sdlgpu/sampler_cache.h"

#include "sdlgpu/gpu_formats.h"

namespace rhi::detail {

SDL_GPUSamplerCreateInfo sampler_info(const Sampler& sampler) {
    SDL_GPUSamplerCreateInfo info{};
    info.min_filter = sdl_filter(sampler.min);
    info.mag_filter = sdl_filter(sampler.mag);
    info.mipmap_mode = sdl_mipmap_mode(sampler.mip);
    info.address_mode_u = sdl_address_mode(sampler.u);
    info.address_mode_v = sdl_address_mode(sampler.v);
    info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_REPEAT;   // 2D textures only
    info.mip_lod_bias = sampler.lod_bias;
    info.min_lod = 0.0f;
    info.max_lod = sampler.mipmaps ? 1000.0f : 0.0f;   // 1000: no limit; 0: level 0 only
    return info;
}

SamplerCache::~SamplerCache() {
    for (const auto& entry : samplers_) SDL_ReleaseGPUSampler(device_, entry.second);
}

SDL_GPUSampler* SamplerCache::get(const Sampler& sampler, std::string& err) {
    for (const auto& entry : samplers_) {
        if (entry.first == sampler) return entry.second;
    }
    const SDL_GPUSamplerCreateInfo info = sampler_info(sampler);
    SDL_GPUSampler* created = SDL_CreateGPUSampler(device_, &info);
    if (!created) {
        err = std::string("SDL_CreateGPUSampler: ") + SDL_GetError();
        return nullptr;
    }
    samplers_.emplace_back(sampler, created);
    return created;
}

}  // namespace rhi::detail
