#include "sdlgpu/fixed_programs.h"

#include "fixed_shaders.h"   // generated in the build tree by libs/rhi/cmake/embed_shaders.cmake

namespace rhi::detail {

ShaderBlob fixed_vertex_program() {
    return ShaderBlob{generated::kFixedVertexShader, sizeof generated::kFixedVertexShader};
}

ShaderBlob fixed_pixel_program() {
    return ShaderBlob{generated::kFixedPixelShader, sizeof generated::kFixedPixelShader};
}

}  // namespace rhi::detail
