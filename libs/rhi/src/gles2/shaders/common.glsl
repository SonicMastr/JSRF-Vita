// Shared by the GLES2 backend's programs (spec M13 section 3, M15): the precision, the values the program key uses, and what
// the vertex program hands the pixel programs. The backend puts "#version 100" and this file in front of each program
// (gles2/programs.cpp); it is the GLSL counterpart of libs/rhi/src/sdlgpu/shaders/fixed_common.hlsli.
//
// Every source is plain ASCII, GLSL ES 1.00's character set (libs/rhi/cmake/embed_glsl.cmake checks it).
// Constants are #defines, not const globals: on the Vita, vitaGL translates GLSL to Cg, where a global that is not
// static is a uniform.

#ifdef GL_ES
precision highp float;   // the combiner arithmetic needs full float precision (vitaGL accepts and ignores the word)
#endif

// The rhi enums' numeric values, as the program key uniforms carry them. static_asserts in
// libs/rhi/src/program_uniforms.cpp pin each one.
#define VERTEX_MODE_FIXED_FUNCTION 0.0      // rhi::VertexMode
#define VERTEX_MODE_PRE_TRANSFORMED 1.0
#define TEX_SOURCE_UV0 0.0                  // rhi::TexSource
#define TEX_SOURCE_UV1 1.0
#define TEX_SOURCE_CAMERA_SPACE_NORMAL 2.0
#define OP_DISABLE 0.0                      // rhi::StageOp
#define OP_MODULATE 1.0
#define OP_SELECT_ARG1 2.0
#define OP_SELECT_ARG2 3.0
#define OP_BLEND_TEXTURE_ALPHA 4.0
#define ARG_TEXTURE 0.0                     // rhi::StageArg
#define ARG_CURRENT 1.0
#define ARG_DIFFUSE 2.0
#define CMP_NEVER 0.0                       // rhi::CompareFunc
#define CMP_LESS 1.0
#define CMP_EQUAL 2.0
#define CMP_LESS_EQUAL 3.0
#define CMP_GREATER 4.0
#define CMP_NOT_EQUAL 5.0
#define CMP_GREATER_EQUAL 6.0
#define CMP_ALWAYS 7.0

// What the vertex program hands the pixel programs, interpolated per pixel.
varying vec4 frag_diffuse;
varying vec4 frag_specular;
varying vec4 frag_uv0;   // stage 0's texture coordinates, all four (PROJECT2D divides by w; spec M5-D5)
varying vec4 frag_uv1;   // stage 1's
varying vec4 frag_uv2;   // stage 2's (vertex programs' oT2 and UV set 2)
varying vec4 frag_uv3;   // stage 3's
