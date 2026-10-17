#pragma once
// The key of a fixed-function or pre-transformed vertex program (spec M17-D9a, D10). It is its own header because two
// tasks need it: the key derivation (program_keys.h) fills it from a draw, and the Cg emitter (plan Task 18,
// fixed_vertex_cg.h) writes the program it names. Portable code.
#include <rhi/draw_types.h>

namespace rhi::gxm::m17 {

// Every field is a compile-time branch of the program, not a uniform (M17-D9a). Fields a mode does not read are held
// at their defaults by the key derivation, so two draws with the same program have equal keys: a pre-transformed
// program has no lighting and no texture matrices, and reads only whether a stage's source is UV1 (plan ruling R8).
struct FixedVertexKey {
    VertexMode mode = VertexMode::FixedFunction;   // FixedFunction or PreTransformed, never Nv2a
    bool lighting = false;
    TexSource tex_source[2] = {TexSource::UV0, TexSource::UV0};
    bool tex_matrix[2] = {false, false};
    bool diffuse_d3dcolor = false;     // the Diffuse attribute is a D3DCOLOR (UByte4Norm): stored B,G,R,A, swizzled .zyxw
    bool specular_d3dcolor = false;
    bool point_size_input = false;     // the layout has a PointSize attribute
    bool points = false;               // the primitive class is a point list
    // The draw's fragment program is a stage-family one (no combiners). A stage program reads COLOR0 and the .xy of
    // TEXCOORD0 and TEXCOORD1 only (gles2/stage_source.cpp, NativeCg), so the vertex program writes nothing else
    // (fixed_vertex_cg.h). A combiner program reads every output.
    bool stage_fragment = false;

    friend bool operator==(const FixedVertexKey& a, const FixedVertexKey& b) {
        return a.mode == b.mode && a.lighting == b.lighting && a.tex_source[0] == b.tex_source[0] &&
               a.tex_source[1] == b.tex_source[1] && a.tex_matrix[0] == b.tex_matrix[0] &&
               a.tex_matrix[1] == b.tex_matrix[1] && a.diffuse_d3dcolor == b.diffuse_d3dcolor &&
               a.specular_d3dcolor == b.specular_d3dcolor && a.point_size_input == b.point_size_input &&
               a.points == b.points && a.stage_fragment == b.stage_fragment;
    }
    friend bool operator!=(const FixedVertexKey& a, const FixedVertexKey& b) { return !(a == b); }
};

}  // namespace rhi::gxm::m17
