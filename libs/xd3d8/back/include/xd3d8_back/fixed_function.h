#pragma once
// The vertex half of a fixed-function draw (spec M3b §4.4 "Vertex shader, fixed-function mode"; ruling R6): what the
// fixed GPU program needs besides the vertices.
#include <rhi/rhi.h>

#include "xd3d8_back/back_log.h"
#include "xd3d8_back/back_state.h"
#include "xd3d8_back/d3d_layouts.h"
#include "xd3d8_back/shadow_view.h"

namespace xd3d8::detail {

// out = a x b for D3D's row-vector convention (v x M): applying a, then b. out may alias a or b.
void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out);

// For a draw with FVF `fvf`: sets key.vertex = FixedFunction, key.lighting, key.tex_source[0..1] and
// key.tex_matrix[0..1], and every field of `uniforms`. Call it after pixel_key(): a stage the key leaves inactive
// (colour and alpha op Disable) gets UV0 and no texture matrix, without warnings. Reads the transforms, material and
// lights (`state`), LIGHTING and AMBIENT (D3D_g_RenderState) and stages 0-1's TEXCOORDINDEX and TEXTURETRANSFORMFLAGS
// (`shadows`, the draw's snapshot). tex_source[n] and tex_matrix[n] describe D3D stage n (ruling R8). Warnings go to
// `log`.
//
// What the fixed vertex program does with them (libs/rhi/src/sdlgpu/shaders/fixed.vs.hlsl, spec §4.4):
//  * position x world_view_proj (WORLD0 x VIEW x PROJECTION, row vectors);
//  * a normal reaches camera space through world_view's upper 3x3 (WORLD0 x VIEW; D3D uses its inverse transpose,
//    the same for rotations and uniform scales: approximate shading, spec §1);
//  * stage n's coordinates: UV set 0 or 1 as (u, v, 1, 0), or the camera-space normal as (nx, ny, nz, 1); times
//    tex_matrix[n] when key.tex_matrix[n] (the matrix as the game set it, D3D's convention); x and y are used;
//  * when key.lighting: diffuse = saturate(material_emissive + ambient + light_ambient
//                                          + max(0, dot(N, -light_direction)) x light_diffuse x material_diffuse),
//    alpha = material_diffuse.a; light_direction is camera space, normalised, the direction the light travels.
void fixed_function_program(const ShadowView& shadows, const BackState& state, DWORD fvf, rhi::ProgramKey& key,
                            rhi::VertexUniforms& uniforms, const BackLog& log);

}  // namespace xd3d8::detail
