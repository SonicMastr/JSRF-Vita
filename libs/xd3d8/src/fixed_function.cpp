// Fixed-function vertex processing, CPU side (spec M3b §4.4; survey §2.2: WORLD holds view x world, VIEW is
// identity, PROJECTION a standard D3D projection with z/w in [0, 1]).
#include "fixed_function.h"

#include <xkrnl/log.h>

#include <cstring>

#include "render_states.h"

namespace xd3d8::detail {
namespace {

// StateBlock::transforms slots: D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9 (state.h).
constexpr size_t kView = 0, kProjection = 1, kWorld0 = 6;
// TEXCOORDINDEX: the UV set in the low word, the generation mode in the high word (facts §7 "TCI high word").
constexpr DWORD kTexgenMask = 0xFFFF0000;
constexpr DWORD kUvSetMask = 0x0000FFFF;
// FVF TEXCOUNT, bits 8-11 (facts §6).
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexCountMask = 0xF;

void store(const D3DMATRIX& m, float (&out)[16]) {
    std::memcpy(out, m.m, sizeof out);   // D3DMATRIX is row-major, as VertexUniforms is
}

// Whether pixel_key left stage `stage` active (ruling R8: rhi stage n is D3D stage n).
bool stage_used(const rhi::ProgramKey& key, DWORD stage) {
    return key.stages[stage].color_op != rhi::StageOp::Disable || key.stages[stage].alpha_op != rhi::StageOp::Disable;
}

// Where stage `stage` takes its texture coordinates from, for the FVF's vertices.
rhi::TexSource texture_source(DWORD stage, DWORD fvf) {
    const DWORD index = stage_state(stage, kTssTexCoordIndex);
    if ((index & kTexgenMask) != 0)
        xkrnl::warn_once("fixed-function texgen", index,
                         "texture-coordinate generation is not drawn yet; the stage reads the UV set in the low word");
    const DWORD set = index & kUvSetMask;
    const DWORD sets = (fvf >> kFvfTexCountShift) & kFvfTexCountMask;
    if (set == 1 && sets >= 2) return rhi::TexSource::UV1;
    if (set != 0 && sets != 0)
        xkrnl::warn_once("fixed-function texgen", index,
                         "TEXCOORDINDEX names a UV set the vertices do not have (or one past set 1); UV set 0 is used");
    return rhi::TexSource::UV0;   // also when the vertices have no UV set at all: the stage reads nothing useful
}

}  // namespace

void multiply(const D3DMATRIX& a, const D3DMATRIX& b, D3DMATRIX& out) {
    D3DMATRIX r{};
    for (int i = 0; i < 4; ++i) {
        for (int j = 0; j < 4; ++j) {
            float sum = 0.0f;
            for (int k = 0; k < 4; ++k) sum += a.m[i][k] * b.m[k][j];
            r.m[i][j] = sum;
        }
    }
    out = r;   // through a temporary, so out may alias a or b
}

void fixed_function_program(const Device& d, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& uniforms) {
    const StateBlock& s = d.state;
    key.vertex = rhi::VertexMode::FixedFunction;
    // Lighting is not drawn yet. The game's lit draws (FVF 0x1118 and some 0x112, without vertex colour) then read
    // opaque white, which is what their lighting saturates to anyway (facts §8).
    key.lighting = false;
    std::memset(&uniforms, 0, sizeof uniforms);
    for (DWORD stage = 0; stage < 2; ++stage) {
        key.tex_source[stage] = stage_used(key, stage) ? texture_source(stage, fvf) : rhi::TexSource::UV0;
        key.tex_matrix[stage] = false;
    }
    // The game keeps VIEW at identity and puts view x world into WORLD0 (survey §2.2); the product covers both.
    D3DMATRIX world_view, world_view_proj;
    multiply(s.transforms[kWorld0], s.transforms[kView], world_view);
    multiply(world_view, s.transforms[kProjection], world_view_proj);
    store(world_view_proj, uniforms.world_view_proj);
}

}  // namespace xd3d8::detail
