#include "sdlgpu/fixed_resources.h"

#include <cstring>

#include "sdlgpu/fixed_programs.h"
#include "sdlgpu/pipeline_cache.h"

namespace rhi::detail {
namespace {

// The default of each attribute, one float4 per AttribSlot in slot order (D3D's defaults for a missing attribute):
// position (0,0,0,1), normal 0, diffuse opaque white, specular 0, UV0-UV3 (0,0,0,1).
const float kDefaultAttributes[8][4] = {
    {0, 0, 0, 1}, {0, 0, 0, 0}, {1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1}, {0, 0, 0, 1},
};
static_assert(sizeof kDefaultAttributes == kDefaultsStride, "one element of the defaults buffer");

const uint8_t kWhiteTexel[4] = {255, 255, 255, 255};

SDL_GPUShader* create_shader(SDL_GPUDevice* device, ShaderBlob blob, SDL_GPUShaderStage stage, uint32_t samplers,
                             uint32_t uniform_buffers) {
    SDL_GPUShaderCreateInfo info{};
    info.code_size = blob.size;
    info.code = blob.data;
    info.entrypoint = "main";
    info.format = SDL_GPU_SHADERFORMAT_DXBC;
    info.stage = stage;
    info.num_samplers = samplers;
    info.num_uniform_buffers = uniform_buffers;
    return SDL_CreateGPUShader(device, &info);
}

}  // namespace

FixedResources::~FixedResources() {
    if (vertex_shader_) SDL_ReleaseGPUShader(device_, vertex_shader_);
    if (pixel_shader_) SDL_ReleaseGPUShader(device_, pixel_shader_);
    if (white_texture_) SDL_ReleaseGPUTexture(device_, white_texture_);
    if (defaults_buffer_) SDL_ReleaseGPUBuffer(device_, defaults_buffer_);
}

bool FixedResources::create(std::string& err) {
    vertex_shader_ = create_shader(device_, fixed_vertex_program(), SDL_GPU_SHADERSTAGE_VERTEX, 0,
                                   kFixedVertexUniformBuffers);
    pixel_shader_ = create_shader(device_, fixed_pixel_program(), SDL_GPU_SHADERSTAGE_FRAGMENT, kFixedPixelSamplers,
                                  kFixedPixelUniformBuffers);
    if (!vertex_shader_ || !pixel_shader_) {
        err = std::string("SDL_CreateGPUShader for the fixed programs: ") + SDL_GetError();
        return false;
    }
    SDL_GPUTextureCreateInfo texture_info{};
    texture_info.type = SDL_GPU_TEXTURETYPE_2D;
    texture_info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
    texture_info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
    texture_info.width = texture_info.height = 1;
    texture_info.layer_count_or_depth = 1;
    texture_info.num_levels = 1;
    white_texture_ = SDL_CreateGPUTexture(device_, &texture_info);
    SDL_GPUBufferCreateInfo buffer_info{};
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
    buffer_info.size = kDefaultsStride;
    defaults_buffer_ = SDL_CreateGPUBuffer(device_, &buffer_info);
    if (!white_texture_ || !defaults_buffer_) {
        err = std::string("cannot create the fixed texture and vertex defaults: ") + SDL_GetError();
        return false;
    }
    return upload(err);
}

// One transfer buffer: the attribute defaults at byte 0, the white texel after them.
bool FixedResources::upload(std::string& err) {
    SDL_GPUTransferBufferCreateInfo transfer_info{};
    transfer_info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
    transfer_info.size = kDefaultsStride + sizeof kWhiteTexel;
    SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device_, &transfer_info);
    if (!transfer) {
        err = std::string("SDL_CreateGPUTransferBuffer: ") + SDL_GetError();
        return false;
    }
    auto* mapped = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(device_, transfer, false));
    if (!mapped) {
        err = std::string("SDL_MapGPUTransferBuffer: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        return false;
    }
    std::memcpy(mapped, kDefaultAttributes, kDefaultsStride);
    std::memcpy(mapped + kDefaultsStride, kWhiteTexel, sizeof kWhiteTexel);
    SDL_UnmapGPUTransferBuffer(device_, transfer);

    SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(device_);
    if (!cmd) {
        err = std::string("SDL_AcquireGPUCommandBuffer: ") + SDL_GetError();
        SDL_ReleaseGPUTransferBuffer(device_, transfer);
        return false;
    }
    SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(cmd);
    const SDL_GPUTransferBufferLocation defaults_source{transfer, 0};
    const SDL_GPUBufferRegion defaults_destination{defaults_buffer_, 0, kDefaultsStride};
    SDL_UploadToGPUBuffer(copy, &defaults_source, &defaults_destination, false);
    const SDL_GPUTextureTransferInfo texel_source{transfer, kDefaultsStride, 0, 0};
    SDL_GPUTextureRegion texel_destination{};
    texel_destination.texture = white_texture_;
    texel_destination.w = texel_destination.h = texel_destination.d = 1;
    SDL_UploadToGPUTexture(copy, &texel_source, &texel_destination, false);
    SDL_EndGPUCopyPass(copy);
    const bool submitted = SDL_SubmitGPUCommandBuffer(cmd);
    SDL_ReleaseGPUTransferBuffer(device_, transfer);   // SDL keeps it until the copy has run
    if (!submitted) err = std::string("SDL_SubmitGPUCommandBuffer: ") + SDL_GetError();
    return submitted;
}

}  // namespace rhi::detail
