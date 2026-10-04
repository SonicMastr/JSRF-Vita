#pragma once
// The vertex half of a fixed-function draw (spec M3b §4.4 "Vertex shader, fixed-function mode"; ruling R6): what the
// fixed GPU program needs besides the vertices.
#include <rhi/rhi.h>

#include "device.h"
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

// out = a x b for D3D's row-vector convention (v x M): applying a, then b. out may alias a or b.
void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out);

// For a draw with FVF `fvf`: sets key.vertex = FixedFunction, key.lighting, key.tex_source[0..1] and
// key.tex_matrix[0..1], and every field of `uniforms`. Call it after pixel_key(): a stage the key leaves inactive
// (colour and alpha op Disable) gets UV0 and no texture matrix, without warnings. tex_source[n] and tex_matrix[n]
// describe D3D stage n (ruling R8).
//
// What the fixed vertex program does with them (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl):
//  * position x world_view_proj (WORLD0 x VIEW x PROJECTION, row vectors);
//  * stage n reads UV set 0 or 1, as tex_source[n] names it.
// Lighting (key.lighting stays false), texture-coordinate generation (the stage reads the set in TEXCOORDINDEX's low
// word, with a warning) and texture matrices (tex_matrix stays false) are not drawn yet.
void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms);

}  // namespace xd3d8::detail
