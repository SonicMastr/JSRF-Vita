// Shared by rhi's fixed GPU programs (spec M3b §4.4): the values the program key uses and the interface from the
// vertex program to the pixel program.
//
// Each uniform block is declared in the program that reads it and mirrors a C++ struct whose size is static_asserted:
//   VertexUniforms (fixed.vs.hlsl)  rhi::VertexUniforms                    libs/rhi/include/rhi/draw_types.h
//   VertexKey      (fixed.vs.hlsl)  rhi::detail::VertexKeyUniforms         libs/rhi/src/sdlgpu/program_uniforms.h
//   PixelUniforms  (fixed.ps.hlsl)  rhi::PixelUniforms                     libs/rhi/include/rhi/draw_types.h
//   PixelKey       (fixed.ps.hlsl)  rhi::detail::PixelKeyUniforms          libs/rhi/src/sdlgpu/program_uniforms.h
//   CombinerUniforms (fixed.ps.hlsl) rhi::CombinerUniforms                 libs/rhi/include/rhi/draw_types.h
// Registers follow SDL GPU's DXBC binding model (SDL_gpu.h, SDL_CreateGPUShader): vertex-program uniform buffers are
// (b[n], space1); pixel-program textures and samplers are (t[n], space2) and (s[n], space2), uniform buffers
// (b[n], space3). Slot 0 of each program holds its uniforms, slot 1 its key; the pixel program's slot 2 holds the
// register-combiner configuration (spec M5-D1).

#ifndef RHI_FIXED_COMMON_HLSLI
#define RHI_FIXED_COMMON_HLSLI

// The rhi enums' numeric values. static_asserts in libs/rhi/src/sdlgpu/program_uniforms.cpp pin each one.
#define VERTEX_MODE_FIXED_FUNCTION 0      // rhi::VertexMode
#define VERTEX_MODE_PRE_TRANSFORMED 1
#define TEX_SOURCE_UV0 0                  // rhi::TexSource
#define TEX_SOURCE_UV1 1
#define TEX_SOURCE_CAMERA_SPACE_NORMAL 2
#define OP_DISABLE 0                      // rhi::StageOp
#define OP_MODULATE 1
#define OP_SELECT_ARG1 2
#define OP_SELECT_ARG2 3
#define OP_BLEND_TEXTURE_ALPHA 4
#define ARG_TEXTURE 0                     // rhi::StageArg
#define ARG_CURRENT 1
#define ARG_DIFFUSE 2
#define CMP_NEVER 0                       // rhi::CompareFunc
#define CMP_LESS 1
#define CMP_EQUAL 2
#define CMP_LESS_EQUAL 3
#define CMP_GREATER 4
#define CMP_NOT_EQUAL 5
#define CMP_GREATER_EQUAL 6
#define CMP_ALWAYS 7

// What the vertex program hands the pixel program, interpolated per pixel.
struct Interpolants {
    float4 diffuse : TEXCOORD0;
    float4 specular : TEXCOORD1;
    float4 uv0 : TEXCOORD2;      // stage 0's texture coordinates, all four (PROJECT2D divides by w; spec M5-D5)
    float4 uv1 : TEXCOORD3;      // stage 1's
    float4 uv2 : TEXCOORD4;      // stage 2's (vertex programs' oT2 and UV set 2)
    float4 uv3 : TEXCOORD5;      // stage 3's
    float4 position : SV_Position;
};

#endif
