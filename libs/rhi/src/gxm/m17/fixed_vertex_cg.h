#pragma once
// M17 native GXM renderer: the Cg of the fixed-function and pre-transformed vertex programs (spec M17-D9a, D6, D9;
// plan Task 18). Portable code: it writes text and calls no libgxm function.
//
// The program is the Cg twin of libs/rhi/src/gles2/shaders/fixed.vert.glsl (and fixed.vs.hlsl, spec M3b section 4.4),
// which is the oracle: the arithmetic is the same term for term. Three things differ, all on purpose:
//   - every field of the FixedVertexKey is a compile-time branch, so the program has no run-time key uniforms and a
//     program contains only the code its key can reach;
//   - the clip tail converts depth once ([0, w] to [-w, w]) and does not negate y, because GXM's viewport has a
//     negative y scale (spec M17-D4, orientation);
//   - the point size is written only by a point program (libgxm needs PSIZE for SCE_GXM_PRIMITIVE_POINTS and the
//     other programs must not write it), as max(1, PointSize) or 1.
// The same terms need not round the same: the bank compiles these programs at -O3 with fast math, which sums v * M
// as r3 + z r2 + y r1 + x r0 in three mads, where vitaGL's -O1 compile of the GLSL sums ((x r0 + y r1) + z r2) + r3.
// A key's GLES2-arithmetic twin (FixedVertexKey::gles2_arithmetic, --gxm-gles2-compat, spec M17-D1) writes every
// transform as mul(v, float4x4(rows)), as vitaGL's translation does, and the bank compiles it at -O1, so its
// positions, depths, normals and coordinates are the GLES2 program's bit for bit.
//
// Interface of the program:
//   attributes   one per rhi::AttribSlot, ATTR0 (position) to ATTR8 (point size), all float4 but the point size. The
//                host feeds an absent attribute from the constant default stream (spec M17-D9a); a D3DCOLOR arrives as
//                B, G, R, A and is swizzled .zyxw when its key bit is set. A program declares the attributes it does
//                not read too, and the compiler strips them; fixed_vertex_attributes_read() names the ones left.
//   outputs      POSITION, COLOR0 (diffuse), COLOR1 (specular), TEXCOORD0-3 (contiguous from 0, so the fragment
//                program is patched without the vertex program, spec M17-D9), and PSIZE for points. With the key's
//                stage_fragment (the draw's fragment program is a stage one) only what a stage program reads:
//                POSITION, COLOR0, and the .xy of stages 0 and 1 as float2 TEXCOORD0 and TEXCOORD1 (still one range
//                from 0), plus PSIZE for points; the specular colour and UV2-3 are then not read either.
//   uniforms     rhi::VertexUniforms in one `#pragma register_buffer BUFFER[0]` block (spec M17-D6), with
//                world_view_proj's z column (elements 2, 6, 10, 14) doubled by the CPU (UniformPlanner::fixed_block;
//                the clip tail then subtracts w once), declared field by field in struct order, so each field sits at
//                the offset it has in the C++ struct
//                (vertex_uniform_fields()). A program declares the prefix of the struct it reads: the fields
//                before a used field are declared as padding, the fields after the last used one are not, so a draw
//                with no lighting needs only the first rows of secondary-attribute space. The CPU writes all 352
//                bytes either way (uniform_plan.h). A pre-transformed program has no uniforms.
#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

#include <rhi/draw_types.h>

#include "fixed_vertex_key.h"

namespace rhi::gxm::m17 {

// One field of rhi::VertexUniforms as the Cg declares it: float4 rows, `rows` of them (a matrix is 4), starting at byte
// `offset` of the struct. The names are the GLSL uniform names (a stage's texture matrix is tex_matrix0 or tex_matrix1).
struct VertexUniformField {
    const char* name;
    size_t offset;
    unsigned rows;
};

constexpr size_t kVertexUniformFieldCount = 10;

// The fields in struct order. Static assertions in fixed_vertex_cg.cpp tie every offset to offsetof(VertexUniforms).
const std::array<VertexUniformField, kVertexUniformFieldCount>& vertex_uniform_fields();

// The attributes the program reads, as a mask with bit `unsigned(AttribSlot)` set. psp2cgc strips an attribute the body
// does not read and numbers the remaining ones' registers in declaration order (ascending slot), not by their ATTRn
// semantic: a program that reads only position, normal, UV2 and UV3 has them at registers 0, 4, 8 and 12 (psp2cgnm,
// SDK 3.5.0). The host binds the vertex stream attributes of exactly this set, in this order, to consecutive float4
// registers (4 each; the PointSize float takes 1).
uint32_t fixed_vertex_attributes_read(const FixedVertexKey& key);

// The Cg source (profile sce_vp_psp2) of the program `key` names. A FixedFunction or PreTransformed key gives a program;
// the Nv2a mode has its own emitter (plan Task 19) and gives an empty string here.
std::string build_fixed_vertex_cg(const FixedVertexKey& key);

}  // namespace rhi::gxm::m17
