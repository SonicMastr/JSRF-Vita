#pragma once
// What every draw binds besides its own data (spec M3b §4.4): the two fixed programs, a 1x1 opaque white texture for
// the stages a draw leaves without a texture (the pixel program samples both stages before branching), and the
// one-element buffer of default vertex attributes (pipeline_cache.h, shaders/fixed.vs.hlsl).
#include <SDL3/SDL_gpu.h>

#include <string>

namespace rhi::detail {

class FixedResources {
public:
    explicit FixedResources(SDL_GPUDevice* device) : device_(device) {}
    ~FixedResources();
    FixedResources(const FixedResources&) = delete;
    FixedResources& operator=(const FixedResources&) = delete;

    // Creates the shaders, the texture and the buffer, and uploads the texture and the buffer (one submitted copy).
    bool create(std::string& err);
    SDL_GPUShader* vertex_shader() const { return vertex_shader_; }
    SDL_GPUShader* pixel_shader() const { return pixel_shader_; }
    SDL_GPUTexture* white_texture() const { return white_texture_; }
    SDL_GPUBuffer* defaults_buffer() const { return defaults_buffer_; }

private:
    bool upload(std::string& err);

    SDL_GPUDevice* device_;
    SDL_GPUShader* vertex_shader_ = nullptr;
    SDL_GPUShader* pixel_shader_ = nullptr;
    SDL_GPUTexture* white_texture_ = nullptr;
    SDL_GPUBuffer* defaults_buffer_ = nullptr;
};

}  // namespace rhi::detail
