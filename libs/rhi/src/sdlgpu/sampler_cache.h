#pragma once
// One SDL_GPUSampler per rhi::Sampler (spec M3b §4.2).
#include <SDL3/SDL_gpu.h>

#include <string>
#include <utility>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

// The SDL description of `sampler`. Without mipmaps (MIPFILTER NONE, facts §8) the LOD is clamped to level 0.
SDL_GPUSamplerCreateInfo sampler_info(const Sampler& sampler);

class SamplerCache {
public:
    explicit SamplerCache(SDL_GPUDevice* device) : device_(device) {}
    ~SamplerCache();
    SamplerCache(const SamplerCache&) = delete;
    SamplerCache& operator=(const SamplerCache&) = delete;

    // The sampler for `sampler`, created on first use. nullptr with `err` set when SDL refuses to create it.
    SDL_GPUSampler* get(const Sampler& sampler, std::string& err);

private:
    SDL_GPUDevice* device_;
    std::vector<std::pair<Sampler, SDL_GPUSampler*>> samplers_;   // a handful per frame: a linear search is enough
};

}  // namespace rhi::detail
