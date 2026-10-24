// The vertex half of fixed-function draws (spec M3b §4.4): transforms, texture-coordinate sources and matrices, and
// lighting. Shading here is approximate by design (spec §1: exact shading is M5); each approximation is named below.
#include "xd3d8_back/fixed_function.h"

#include <xshader/combiner.h>

#include <cmath>
#include <cstring>

namespace xd3d8::detail {
namespace {

// BackState::transforms slots: D3DTS_VIEW 0, PROJECTION 1, TEXTURE0-3 2-5, WORLD0-3 6-9 (back_state.h).
constexpr size_t kView = 0, kProjection = 1, kTexture0 = 2, kWorld0 = 6;
// TEXCOORDINDEX: the UV set in the low word, the generation mode in the high word (facts §7 "TCI high word").
constexpr DWORD kTexgenMask = 0xFFFF0000;
constexpr DWORD kTexgenCameraSpaceNormal = 0x00010000;
constexpr DWORD kUvSetMask = 0x0000FFFF;
// TEXTURETRANSFORMFLAGS: 0 DISABLE, 2 COUNT2, the only value the game sets (facts §7 "D3DTTFF", §8).
constexpr DWORD kTextureTransformDisable = 0;
constexpr DWORD kTextureTransformCount2 = 2;
// FVF bits (facts §6).
constexpr DWORD kFvfPositionMask = 0x00E;
constexpr DWORD kFvfXyzRhw = 0x004;
constexpr DWORD kFvfNormal = 0x010;
constexpr DWORD kFvfDiffuse = 0x040;
constexpr DWORD kFvfTexCountShift = 8;
constexpr DWORD kFvfTexCountMask = 0xF;
constexpr DWORD kLightDirectional = 3;   // D3DLIGHT_DIRECTIONAL (facts §8 item 11: "type 3 (DIRECTIONAL)")

void store(const D3DMATRIX& m, float (&out)[16]) {
    std::memcpy(out, m.m, sizeof out);   // D3DMATRIX is row-major, as VertexUniforms is
}

void store(float x, float y, float z, float w, float (&out)[4]) {
    out[0] = x;
    out[1] = y;
    out[2] = z;
    out[3] = w;
}

// One channel of a D3DCOLOR (0xAARRGGBB) as 0..1.
float channel(D3DCOLOR color, int shift) {
    return float((color >> shift) & 0xFF) / 255.0f;
}

// Whether stage `stage` reads texture coordinates. With fixed-function stages: pixel_key left it active (ruling R8:
// rhi stage n is D3D stage n). Under a pixel shader pixel_key leaves every stage Disable, and the combiners read a
// stage whose PSTEXTUREMODES mode is not NONE (spec M5-D5).
bool stage_used(const ShadowView& shadows, const rhi::ProgramKey& key, DWORD stage) {
    namespace cmb = xshader::combiner;
    if (key.combiners) return cmb::texture_mode(shadows.render_state(kRsPsTextureModes), int(stage)) != cmb::kModeNone;
    // Only combiners have stages 2 and 3 (M5-D5); the fixed-function key holds two stages.
    if (stage >= 2) return false;
    return key.stages[stage].color_op != rhi::StageOp::Disable || key.stages[stage].alpha_op != rhi::StageOp::Disable;
}

// Where stage `stage` takes its texture coordinates from, for the FVF's vertices.
rhi::TexSource texture_source(const ShadowView& shadows, DWORD stage, DWORD fvf, const BackLog& log) {
    const DWORD index = shadows.stage_state(stage, kTssTexCoordIndex);
    const DWORD texgen = index & kTexgenMask;
    if (texgen == kTexgenCameraSpaceNormal) {
        if ((fvf & kFvfNormal) != 0) return rhi::TexSource::CameraSpaceNormal;
        log.warn_once("fixed-function texgen", fvf, "CAMERASPACENORMAL without vertex normals; UV set 0 is used");
        return rhi::TexSource::UV0;
    }
    if (texgen != 0) {
        log.warn_once("fixed-function texgen", index,
                         "a texture-coordinate generation mode other than CAMERASPACENORMAL; UV set 0 is used");
        return rhi::TexSource::UV0;
    }
    const DWORD set = index & kUvSetMask;
    const DWORD sets = (fvf >> kFvfTexCountShift) & kFvfTexCountMask;
    if (set == 1 && sets >= 2) return rhi::TexSource::UV1;
    if (set != 0 && sets != 0)
        log.warn_once("fixed-function texgen", index,
                         "TEXCOORDINDEX names a UV set the vertices do not have (or one past set 1); UV set 0 is used");
    return rhi::TexSource::UV0;   // also when the vertices have no UV set at all: the stage reads nothing useful
}

bool texture_transform_enabled(const ShadowView& shadows, DWORD stage, const BackLog& log) {
    const DWORD flags = shadows.stage_state(stage, kTssTextureTransformFlags);
    if (flags == kTextureTransformDisable) return false;
    if (flags != kTextureTransformCount2)
        log.warn_once("fixed-function texture transform", flags,
                         "TEXTURETRANSFORMFLAGS other than COUNT2; applied as COUNT2 (x and y, no projection)");
    return true;
}

// The one light M3b draws: the lowest-indexed enabled directional light (facts §8 item 11: the game enables only light
// 0, a directional light). Other enabled lights warn once and are ignored.
const D3DLIGHT8* directional_light(const BackState& s, const BackLog& log) {
    const D3DLIGHT8* chosen = nullptr;
    for (const auto& [index, slot] : s.lights) {
        if (!slot.enabled) continue;
        if (slot.light.Type != kLightDirectional) {
            log.warn_once("fixed-function lighting", slot.light.Type,
                             "only directional lights are drawn; this light is ignored");
            continue;
        }
        if (chosen) {
            log.warn_once("fixed-function lighting", index,
                             "more than one enabled directional light; only the first is drawn");
            continue;
        }
        chosen = &slot.light;
    }
    return chosen;
}

// D3D8's lit diffuse colour (DirectX 8 SDK, "Mathematics of Lighting"), reduced to what M3b draws (spec §4.4):
// emissive + ambient (AMBIENT x material ambient) + the light's ambient x material ambient + one directional light's
// diffuse term; specular is off on every lit draw of the game (facts §8). Material colour sources are not modelled:
// the lit draws have no vertex colour, so D3D uses the material too (facts §8).
void lighting(const ShadowView& shadows, const BackState& s, DWORD fvf, rhi::ProgramKey& key, rhi::VertexUniforms& u,
              const BackLog& log) {
    store(0, 0, 0, 0, u.light_direction);
    store(0, 0, 0, 0, u.light_diffuse);
    store(0, 0, 0, 0, u.light_ambient);
    store(0, 0, 0, 0, u.ambient);
    store(0, 0, 0, 0, u.material_emissive);
    store(0, 0, 0, 0, u.material_diffuse);
    key.lighting = false;
    if (shadows.render_state(kRsLighting) == 0) return;
    if ((fvf & kFvfPositionMask) == kFvfXyzRhw) return;   // D3D never lights pre-transformed vertices (facts amendment 13)
    if ((fvf & kFvfNormal) == 0) {
        log.warn_once("fixed-function lighting", fvf, "LIGHTING without vertex normals; drawn unlit");
        return;
    }
    if ((fvf & kFvfDiffuse) != 0)
        log.warn_once("fixed-function lighting", fvf,
                         "vertex colours with LIGHTING: material colour sources are not modelled; the material is used");
    key.lighting = true;

    const D3DMATERIAL8& m = s.material;
    store(m.Emissive.r, m.Emissive.g, m.Emissive.b, 0, u.material_emissive);
    store(m.Diffuse.r, m.Diffuse.g, m.Diffuse.b, m.Diffuse.a, u.material_diffuse);
    const D3DCOLOR ambient = shadows.render_state(kRsAmbient);
    store(channel(ambient, 16) * m.Ambient.r, channel(ambient, 8) * m.Ambient.g, channel(ambient, 0) * m.Ambient.b, 0,
          u.ambient);

    const D3DLIGHT8* light = directional_light(s, log);
    if (!light) return;
    store(light->Diffuse.r, light->Diffuse.g, light->Diffuse.b, light->Diffuse.a, u.light_diffuse);
    store(light->Ambient.r * m.Ambient.r, light->Ambient.g * m.Ambient.g, light->Ambient.b * m.Ambient.b, 0,
          u.light_ambient);
    // D3D gives the direction in world space; VIEW takes it to camera space (a direction: w = 0, no translation).
    const D3DMATRIX& view = s.transforms[kView];
    const D3DVECTOR& dir = light->Direction;
    float x = dir.x * view.m[0][0] + dir.y * view.m[1][0] + dir.z * view.m[2][0];
    float y = dir.x * view.m[0][1] + dir.y * view.m[1][1] + dir.z * view.m[2][1];
    float z = dir.x * view.m[0][2] + dir.y * view.m[1][2] + dir.z * view.m[2][2];
    const float length = std::sqrt(x * x + y * y + z * z);
    if (length > 0.0f) {
        x /= length;
        y /= length;
        z /= length;
    }
    store(x, y, z, 0, u.light_direction);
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

void fixed_function_program(const ShadowView& shadows, const BackState& s, DWORD fvf, rhi::ProgramKey& key,
                            rhi::VertexUniforms& uniforms, const BackLog& log) {
    key.vertex = rhi::VertexMode::FixedFunction;
    std::memset(&uniforms, 0, sizeof uniforms);

    // The game keeps VIEW at identity and puts view x world into WORLD0 (survey §2.2); the product covers both.
    const D3DMATRIX& world = s.transforms[kWorld0];
    const D3DMATRIX& view = s.transforms[kView];
    const D3DMATRIX& projection = s.transforms[kProjection];
    BackState::WorldViewMemo& memo = s.world_view_memo;
    if (!memo.valid || std::memcmp(&memo.world, &world, sizeof world) != 0 ||
        std::memcmp(&memo.view, &view, sizeof view) != 0 ||
        std::memcmp(&memo.projection, &projection, sizeof projection) != 0) {
        multiply(world, view, memo.world_view);
        multiply(memo.world_view, projection, memo.world_view_proj);
        memo.world = world;
        memo.view = view;
        memo.projection = projection;
        memo.valid = true;
    }
    store(memo.world_view, uniforms.world_view);
    store(memo.world_view_proj, uniforms.world_view_proj);

    for (DWORD stage = 0; stage < 2; ++stage) {
        const bool used = stage_used(shadows, key, stage);
        key.tex_source[stage] = used ? texture_source(shadows, stage, fvf, log) : rhi::TexSource::UV0;
        key.tex_matrix[stage] = used && texture_transform_enabled(shadows, stage, log);
        // The matrix as the game set it: the program feeds it D3D's (u, v, 1, 0) or (nx, ny, nz, 1) (spec §4.4).
        store(s.transforms[kTexture0 + stage], uniforms.tex_matrix[stage]);
    }
    // Stages 2 and 3, which only the combiners read, take UV sets 2 and 3 as they are (spec M5-D5): the vertex program
    // has no coordinate source or matrix for them. Anything else the game asks for is not drawn, and said once.
    for (DWORD stage = 2; stage < 4; ++stage) {
        if (!stage_used(shadows, key, stage)) continue;
        if (shadows.stage_state(stage, kTssTexCoordIndex) != stage || texture_transform_enabled(shadows, stage, log))
            log.warn_once("pixel-shader stage coordinates", shadows.stage_state(stage, kTssTexCoordIndex),
                             "stages 2 and 3 of a fixed-function draw read UV sets 2 and 3 untransformed");
    }

    lighting(shadows, s, fvf, key, uniforms, log);
}

}  // namespace xd3d8::detail
