#pragma once
// The SDL textures behind rhi texture ids (spec M3b §4.3 Textures, §4.6). The backend has already checked every
// command against its TextureTable (texture_table.h), so the store does not check again.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "rhi/rhi.h"

namespace rhi::detail {

class TextureStore {
public:
    explicit TextureStore(SDL_GPUDevice* device) : device_(device) {}
    ~TextureStore();
    TextureStore(const TextureStore&) = delete;
    TextureStore& operator=(const TextureStore&) = delete;

    bool create(const TextureCreate& create, std::string& err);
    // nullptr / no description for an id the store does not hold.
    SDL_GPUTexture* get(TextureId id) const;
    const TextureDesc* desc(TextureId id) const;

    // Begins a render pass on a target texture (spec M8-D3); begin_render_pass (render_target.h) has the clear rule.
    // A target without a depth texture draws with a scratch depth texture of its size, so every pass has the depth
    // attachment the pipelines are made for. nullptr with `err` set when SDL fails.
    SDL_GPURenderPass* begin_target_pass(SDL_GPUCommandBuffer* cmd, const Target& target, const ClearOp& clear,
                                         std::string& err);
    // Releases the texture. SDL keeps it alive until the command buffers that use it have finished.
    void destroy(TextureId id);

private:
    struct Entry {
        SDL_GPUTexture* texture;
        TextureDesc desc;
        bool written = false;   // a target: drawn into (or cleared) at least once
    };
    struct Scratch {
        uint32_t width, height;
        SDL_GPUTexture* depth;
        bool written;
    };
    SDL_GPUDevice* device_;
    std::unordered_map<TextureId, Entry> textures_;
    std::vector<Scratch> scratch_depths_;   // one per target size that drew without a depth target
};

}  // namespace rhi::detail
