#pragma once
// The fixed GPU programs (spec M3b §4.4, M3b-D3): DXBC shader model 5.1 that fxc compiles from shaders/*.hlsl at
// build time (libs/rhi/CMakeLists.txt), embedded in the binary through the generated header fixed_shaders.h.
#include <cstddef>
#include <cstdint>

namespace rhi::detail {

struct ShaderBlob {
    const uint8_t* data;
    size_t size;
};
ShaderBlob fixed_vertex_program();
ShaderBlob fixed_pixel_program();

// What the programs declare, which SDL_CreateGPUShader must be told (SDL_gpu.h, SDL_CreateGPUShader).
constexpr uint32_t kFixedVertexUniformBuffers = 2;   // b0 VertexUniforms, b1 VertexKey (space1)
constexpr uint32_t kFixedPixelUniformBuffers = 2;    // b0 PixelUniforms, b1 PixelKey (space3)
constexpr uint32_t kFixedPixelSamplers = 2;          // t0/s0 and t1/s1 (space2): stage 0 and stage 1

}  // namespace rhi::detail
