// The boost's picture in one draw: the CPU's side. The game lays two quads over the screen while the player boosts
// (PlayerCameraModes.cpp, DrawListDefault, phase 0x14): an opaque one with the ghost of the frame before under ripples
// (a bump map offsets the small picture: pixel shader 9), and over it a blended one with this frame's picture of the
// scene. kBoostPictureVertex and kBoostPicturePixel (boost_shader.h) make both in one opaque draw. Here are the
// constants they take and the states in which they stand for the two draws. Portable: the PC tests run it against a
// model of the two draws (tests/device_cost/test_boost_picture.cpp).
#pragma once

#include <stdint.h>
#include <string.h>

namespace jet2::device {

struct BoostConstants {
    struct Vertex {
        float bump[4], ghost[4], scene[4];   // each: scale of the screen fraction (xy), then what is added (zw)
        float depth[4];                      // x: the second quad's depth, reversed as the renderer's
    } vertex;
    struct Pixel {
        float bend[4];   // the offset of the small picture from the bump map's (b, g): x = bend.xy . d, y = bend.zw . d
        float mix[4];    // x: the blend of the scene's picture over the ripple; y: the alpha both draws left behind
    } pixel;
};

// `fade` is the game's boostFade (the bump map's corners are fade and 1 - fade), `alpha` its boostAlpha (128..255),
// `matrix` its g_boostBumpMatrix (MAT00, MAT01, MAT10, MAT11) and `depth` the z of its quad drawer. `host_*` is the
// screen's target as drawn (960x544); `ghost_*` and `scene_*` are the guest's sizes of the small picture and the
// scene's picture (128x128, 512x512). The bump map's coordinates come out in the game's units, not the texture's.
inline BoostConstants boost_constants(float fade, uint32_t alpha, const float matrix[4], float depth, int32_t zbias,
                                      uint32_t host_width, uint32_t host_height, uint32_t ghost_width,
                                      uint32_t ghost_height, uint32_t scene_width, uint32_t scene_height) {
    BoostConstants k = {};
    k.vertex.bump[0] = k.vertex.bump[1] = 1 - 2 * fade;
    k.vertex.bump[2] = k.vertex.bump[3] = fade;
    // the first quad's second coordinates: 0..128 across, 16..112 down, in texels
    k.vertex.ghost[0] = 128.0f / ghost_width;
    k.vertex.ghost[1] = 96.0f / ghost_height;
    k.vertex.ghost[3] = 16.0f / ghost_height;
    // the second quad's: 0..512 across, 64..448 down. It is transformed, and the renderer moves such a quad's right
    // and bottom edges out by one over the target's size in clip space, so the screen shows a little less of them.
    const float across = 2.0f * host_width / (2.0f * host_width + 1);
    const float down = 2.0f * host_height / (2.0f * host_height + 1);
    k.vertex.scene[0] = 512.0f / scene_width * across;
    k.vertex.scene[1] = 384.0f / scene_height * down;
    k.vertex.scene[3] = 64.0f / scene_height;
    const float clamped = depth < 0 ? 0.0f : depth > 1 ? 1.0f : depth;
    k.vertex.depth[0] = 1 - clamped + static_cast<float>(zbias * 16 / 16777216.0);
    k.pixel.bend[0] = matrix[0] / ghost_width;
    k.pixel.bend[1] = matrix[2] / ghost_width;
    k.pixel.bend[2] = matrix[1] / ghost_height;
    k.pixel.bend[3] = matrix[3] / ghost_height;
    const float a = (alpha & 0xFF) / 255.0f;
    k.pixel.mix[0] = a;
    k.pixel.mix[1] = a * a + 1 - a;   // the blend's alpha over the alpha 1 of the first draw
    return k;
}

// Whether half a texture stage (its colour or its alpha) takes the stage's texture, by its operation (D3DTOP_*) and the
// arguments ARG0 to ARG2 that the operation reads. Jet2 hands on the current colour where that texture is missing.
inline bool boost_takes_texture(uint32_t op, const uint32_t args[3]) {
    enum : uint32_t { kSelectArg1 = 2, kSelectArg2 = 3, kBlendTextureAlpha = 14, kBlendTextureAlphaPm = 16,
                      kPremodulate = 17, kMultiplyAdd = 23, kLerp = 24 };
    constexpr uint32_t kSourceBits = 0xF, kTexture = 2;   // D3DTA_SELECTMASK's here, D3DTA_TEXTURE
    uint32_t read = 1u << 1 | 1u << 2;                    // bit n: ARGn. Most operations read two
    switch (op) {
        case kBlendTextureAlpha:
        case kBlendTextureAlphaPm: return true;           // whatever they blend, by the texture's alpha
        case kSelectArg1:
        case kPremodulate: read = 1u << 1; break;
        case kSelectArg2: read = 1u << 2; break;
        case kMultiplyAdd:
        case kLerp: read |= 1u << 0; break;
        default: break;
    }
    for (uint32_t n = 0; n < 3; ++n)
        if ((read >> n & 1u) != 0 && (args[n] & kSourceBits) == kTexture) return true;
    return false;
}

// Whether half a stage without a texture leaves the current colour (or alpha) as it is: for want of its texture, or
// because it selects that very argument (D3DTOP_SELECTARG1 is 2, SELECTARG2 is 3; D3DTA_CURRENT is 1, and 0x10 and
// 0x20 are its complement and its alpha). The game's texture settings leave the alpha by the second
// (MGameGL.cpp, setTextureOps).
inline bool boost_passes_on(uint32_t op, const uint32_t args[3]) {
    if (op == 2 && (args[1] & 0x3F) == 1) return true;
    if (op == 3 && (args[2] & 0x3F) == 1) return true;
    return boost_takes_texture(op, args);
}

// Asked where the game draws the first quad, with its two state arrays: the address modes of stage 0, which the bump
// map is read with (U | V << 8 | W << 16), if one draw makes the picture of the two; -1 if the game must draw them.
// What the game sets between the two draws is known: blending on, stage 0 clamped with BLENDTEXTUREALPHA and the
// diffuse alpha (the picture of the scene has no alpha, so its colour alone), no texture on stage 1. The caller has
// seen to it that there is none on stages 2 and 3.
inline int boost_bump_address(const uint32_t * rs, const uint32_t (*tss)[32]) {
    enum { ZFUNC = 57, ALPHAFUNC = 58, ALPHATEST = 60, ALPHAREF = 61, SRCBLEND = 62, DESTBLEND = 63, BLENDOP = 74,
           FOGENABLE = 82, FOGTABLEMODE = 83, FOGSTART = 84, FOGEND = 85, ZENABLE = 124, STENCILENABLE = 125 };
    enum { ADDRESSU = 0, ADDRESSV = 1, ADDRESSW = 2, COLOROP = 12, COLORARG0 = 13, ALPHAOP = 16, ALPHAARG0 = 17,
           TEXTURETRANSFORMFLAGS = 21, TEXCOORDINDEX = 28 };
    // the second draw is source over destination by the source's alpha
    if (rs[SRCBLEND] != 0x302 || rs[DESTBLEND] != 0x303 || rs[BLENDOP] != 0x8006) return -1;
    // both draws must pass the alpha test: alpha 255, and the game's 128..255
    if (rs[ALPHATEST]) {
        const uint32_t func = rs[ALPHAFUNC], ref = rs[ALPHAREF] & 0xFF;
        const bool passes = func == 0x207 || (func == 0x206 && ref <= 128) ||
                            ((func == 0x204 || func == 0x205) && ref < 128);
        if (!passes) return -1;
    }
    // the quads lie 2.45 (the first) and nearer (the second) from the eye, on a depth buffer cleared behind them
    if (rs[ZENABLE] && rs[ZFUNC] != 0x201 && rs[ZFUNC] != 0x203 && rs[ZFUNC] != 0x207) return -1;
    if (rs[STENCILENABLE]) return -1;
    if (rs[FOGENABLE]) {
        // Linear fog mixes (distance - start) / (end - start) of its colour in. Less than half a step of 255 at the
        // first quad, the farther one, leaves both as they are: Kibogaoka's, from 0 to 3500, is 0.18 of a step there.
        float start, end;
        memcpy(&start, &rs[FOGSTART], sizeof start);
        memcpy(&end, &rs[FOGEND], sizeof end);
        if (rs[FOGTABLEMODE] != 3 || !(end > start && (2.45f - start) * 255 < (end - start) * 0.5f)) return -1;
    }
    if (tss[0][TEXCOORDINDEX] != 0 || tss[1][TEXCOORDINDEX] != 1) return -1;
    if (tss[0][TEXTURETRANSFORMFLAGS] || tss[1][TEXTURETRANSFORMFLAGS]) return -1;
    // the second draw's later stages, up to the first that is off: each must pass the colour on
    for (int stage = 1; stage < 4 && tss[stage][COLOROP] > 1; stage++) {
        if (!boost_passes_on(tss[stage][COLOROP], tss[stage] + COLORARG0)) return -1;
        if (tss[stage][ALPHAOP] > 1 && !boost_passes_on(tss[stage][ALPHAOP], tss[stage] + ALPHAARG0)) return -1;
    }
    return static_cast<int>(tss[0][ADDRESSU] | tss[0][ADDRESSV] << 8 | tss[0][ADDRESSW] << 16);
}

}   // namespace jet2::device
