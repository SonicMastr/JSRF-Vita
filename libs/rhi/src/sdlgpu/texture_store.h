#pragma once
// The SDL textures behind rhi texture ids (spec M3b §4.3 Textures, §4.6). The backend has already checked every
// command against its TextureTable (texture_table.h), so the store does not check again.
#include <SDL3/SDL_gpu.h>

#include <string>
#include <unordered_map>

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
    // Releases the texture. SDL keeps it alive until the command buffers that use it have finished.
    void destroy(TextureId id);

private:
    struct Entry {
        SDL_GPUTexture* texture;
        TextureDesc desc;
    };
    SDL_GPUDevice* device_;
    std::unordered_map<TextureId, Entry> textures_;
};

}  // namespace rhi::detail
