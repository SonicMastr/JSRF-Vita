// The boost's picture in one draw (boost_picture.h) against the two draws of the game it stands for: a CPU model of
// both, pixel by pixel, and the states in which the game may ask for the one draw.
#include <doctest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "boost_picture.h"

namespace {

using jet2::device::BoostConstants;
using jet2::device::boost_bump_address;
using jet2::device::boost_constants;

// The screen and the three textures, sized as on the console: the scene picture is wider than its guest 512x512.
constexpr int kHostWidth = 960, kHostHeight = 544;
constexpr int kGhostGuest = 128, kSceneGuest = 512;

struct Colour {
    float r, g, b;
};

// A texture of a smooth, busy pattern, read bilinearly. Texels are 8-bit, as the targets and the bump map are.
struct Texture {
    int width, height;
    bool wrap;
    int seed;

    float texel(int x, int y, int channel) const {
        if (wrap) {
            x = ((x % width) + width) % width;
            y = ((y % height) + height) % height;
        } else {
            x = std::clamp(x, 0, width - 1);
            y = std::clamp(y, 0, height - 1);
        }
        unsigned h = (x * 73856093u) ^ (y * 19349663u) ^ ((channel + seed) * 83492791u);
        h ^= h >> 13;
        // neighbours a few steps apart, not noise: the two paths compute coordinates that differ in the last bit
        int smooth = (x * 3 + y * 5 + channel * 40 + seed * 17) % 512;
        smooth = smooth < 256 ? smooth : 511 - smooth;
        return ((smooth * 7 + static_cast<int>(h % 256u)) / 8) / 255.0f;
    }

    Colour sample(double u, double v) const {
        double x = u * width - 0.5, y = v * height - 0.5;
        int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
        float fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
        float out[3];
        for (int c = 0; c < 3; c++) {
            float top = texel(x0, y0, c) * (1 - fx) + texel(x0 + 1, y0, c) * fx;
            float bottom = texel(x0, y0 + 1, c) * (1 - fx) + texel(x0 + 1, y0 + 1, c) * fx;
            out[c] = top * (1 - fy) + bottom * fy;
        }
        return {out[0], out[1], out[2]};
    }
};

int byte_of(float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f)); }

const Texture kBump = {128, 128, true, 1};
const Texture kGhost = {192, 145, false, 2};
const Texture kScene = {768, 580, false, 3};

// MAT00, MAT01, MAT10, MAT11. The game's g_boostBumpMatrix is 0.8 on the diagonal; a matrix that is not shows
// which component goes where.
const float kMatrix[4] = {0.8f, 0.1f, -0.2f, 0.7f};

struct Pixel {
    int r, g, b, a;
};

// The two draws as the game makes them. The first quad is untransformed and lands exactly on the screen: its corners
// carry u0 = fade or 1 - fade, and u1 0..128 and v1 16..112 texels of the small picture. The second is transformed
// (D3DFVF_XYZRHW): the renderer moves its right and bottom edges out by half a pixel of the target (1 / width of it in
// clip space), and it carries u 0..512, v 64..448 texels of the scene's picture and the alpha of the diffuse colour.
Pixel two_draws(double fx, double fy, float fade, int alpha) {
    const double x = 640 * fx, y = 480 * fy;   // the first quad's guest position under this pixel
    const double u0 = fade + (1 - 2.0 * fade) * x / 640, v0 = fade + (1 - 2.0 * fade) * y / 480;
    const double u1 = 128 * x / 640, v1 = 16 + 96 * y / 480;
    const Colour bend = kBump.sample(u0, v0);
    const double du = bend.b * 2 - 1, dv = bend.g * 2 - 1;
    // x = MAT00 du + MAT10 dv, y = MAT01 du + MAT11 dv
    const double at_x = u1 + kMatrix[0] * du + kMatrix[2] * dv, at_y = v1 + kMatrix[1] * du + kMatrix[3] * dv;
    const Colour ripple = kGhost.sample(at_x / kGhostGuest, at_y / kGhostGuest);
    const int below[3] = {byte_of(ripple.r), byte_of(ripple.g), byte_of(ripple.b)};

    const double x2 = 640 * fx * (2.0 * kHostWidth / (2 * kHostWidth + 1));
    const double y2 = 480 * fy * (2.0 * kHostHeight / (2 * kHostHeight + 1));
    const Colour scene = kScene.sample(512 * x2 / 640 / kSceneGuest, (64 + 384 * y2 / 480) / kSceneGuest);
    const int above[3] = {byte_of(scene.r), byte_of(scene.g), byte_of(scene.b)};

    // the blend of the second draw over the first, in 8 bits; the first draw left alpha 1
    Pixel out;
    out.r = (above[0] * alpha + below[0] * (255 - alpha) + 127) / 255;
    out.g = (above[1] * alpha + below[1] * (255 - alpha) + 127) / 255;
    out.b = (above[2] * alpha + below[2] * (255 - alpha) + 127) / 255;
    out.a = (alpha * alpha + 255 * (255 - alpha) + 127) / 255;
    return out;
}

// The one draw, as kBoostPictureVertex and kBoostPicturePixel compute it from the constants.
Pixel one_draw(double fx, double fy, float fade, int alpha) {
    const BoostConstants k = boost_constants(fade, static_cast<uint32_t>(alpha), kMatrix, 2.45f, 0, kHostWidth,
                                             kHostHeight, kGhostGuest, kGhostGuest, kSceneGuest, kSceneGuest);
    // the triangle's corners carry at = (0,0), (2,0), (0,2): at the pixel (fx, fy) of the screen it is (fx, fy)
    auto at = [&](const float c[4], int axis) { return (axis ? fy : fx) * c[axis] + c[2 + axis]; };
    const Colour bend = kBump.sample(at(k.vertex.bump, 0), at(k.vertex.bump, 1));
    const float du = bend.b * 2 - 1, dv = bend.g * 2 - 1;
    const Colour ripple = kGhost.sample(at(k.vertex.ghost, 0) + k.pixel.bend[0] * du + k.pixel.bend[1] * dv,
                                        at(k.vertex.ghost, 1) + k.pixel.bend[2] * du + k.pixel.bend[3] * dv);
    const Colour scene = kScene.sample(at(k.vertex.scene, 0), at(k.vertex.scene, 1));
    auto mix = [&](float a, float b) { return a + (b - a) * k.pixel.mix[0]; };
    return {byte_of(mix(ripple.r, scene.r)), byte_of(mix(ripple.g, scene.g)), byte_of(mix(ripple.b, scene.b)),
            byte_of(k.pixel.mix[1])};
}

// The game's state as the boost leaves it where it draws the first quad.
struct State {
    uint32_t rs[146] = {};
    uint32_t tss[4][32] = {};

    State() {
        rs[57] = 0x203;    // ZFUNC: LESSEQUAL
        rs[58] = 0x204;    // ALPHAFUNC: GREATER
        rs[60] = 1;        // ALPHATESTENABLE
        rs[61] = 8;        // ALPHAREF
        rs[62] = 0x302;    // SRCBLEND: SRCALPHA
        rs[63] = 0x303;    // DESTBLEND: INVSRCALPHA
        rs[74] = 0x8006;   // BLENDOP: ADD
        rs[124] = 1;       // ZENABLE
        tss[0][0] = 1;     // stage 0 ADDRESSU: wrap
        tss[0][1] = 1;
        tss[0][2] = 1;
        tss[1][0] = 3;
        for (int stage = 0; stage < 4; stage++) {
            tss[stage][12] = 1;        // COLOROP: DISABLE
            tss[stage][16] = 1;        // ALPHAOP: DISABLE
            tss[stage][28] = stage;    // TEXCOORDINDEX
        }
    }

    int ask() const { return boost_bump_address(rs, tss); }
};

uint32_t float_bits(float v) {
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof bits);
    return bits;
}

}   // namespace

TEST_CASE("the boost's one draw makes the picture of the game's two draws") {
    int worst = 0;
    for (float fade : {0.0f, 0.0018f, 0.11f, 0.47f, 0.72f, 1.3f})
        for (int alpha : {128, 160, 200, 252, 255})
            for (int py = 0; py < kHostHeight; py += (py < 3 || py > kHostHeight - 5) ? 1 : 11)
                for (int px = 0; px < kHostWidth; px += (px < 3 || px > kHostWidth - 5) ? 1 : 13) {
                    const double fx = (px + 0.5) / kHostWidth, fy = (py + 0.5) / kHostHeight;
                    const Pixel a = two_draws(fx, fy, fade, alpha), b = one_draw(fx, fy, fade, alpha);
                    const int off = std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b),
                                              std::abs(a.a - b.a)});
                    worst = std::max(worst, off);
                }
    INFO("largest difference in 1/255: ", worst);
    CHECK(worst <= 2);
}

TEST_CASE("the one draw's depth is the second quad's, reversed as the renderer's is") {
    const BoostConstants k = boost_constants(0, 255, kMatrix, 0.25f, 3, kHostWidth, kHostHeight, 128, 128, 512, 512);
    CHECK(k.vertex.depth[0] == doctest::Approx(1 - 0.25f + 3 * 16 / 16777216.0));
    const BoostConstants far = boost_constants(0, 255, kMatrix, 2.45f, 0, kHostWidth, kHostHeight, 128, 128, 512, 512);
    CHECK(far.vertex.depth[0] == 0);   // saturated, as the renderer's vertex shader does
}

TEST_CASE("the game's state of the boost asks for one draw and names the bump map's address modes") {
    State s;
    CHECK(s.ask() == (1 | 1 << 8 | 1 << 16));
    s.tss[0][0] = 3;
    CHECK(s.ask() == (3 | 1 << 8 | 1 << 16));
}

TEST_CASE("the state a boost has on the console asks for one draw") {
    // from the log of a boost on Dogenzaka Hill: stages 1 and 2 are left at the game's texture setting 2, the texture
    // times the current colour, and stage 3 off; no texture is on stage 2, and none on stage 1 at the second quad
    State s;
    s.rs[61] = 0;
    s.rs[84] = float_bits(100);
    s.rs[85] = float_bits(500);
    for (int stage = 0; stage < 3; stage++) {
        const uint32_t setting[8] = {4, 2, 2, stage ? 1u : 0u, 4, 2, 2, stage ? 1u : 0u};
        std::memcpy(&s.tss[stage][12], setting, sizeof setting);
    }
    CHECK(s.ask() >= 0);
}

TEST_CASE("a state the one draw does not stand for keeps the two draws") {
    auto refused = [](auto change) {
        State s;
        change(s);
        return s.ask() < 0;
    };
    CHECK(refused([](State & s) { s.rs[62] = 1; }));         // another source factor
    CHECK(refused([](State & s) { s.rs[63] = 1; }));         // additive
    CHECK(refused([](State & s) { s.rs[74] = 0x800A; }));    // subtract
    CHECK(refused([](State & s) { s.rs[61] = 200; }));       // the blended quad may fail the alpha test
    CHECK(refused([](State & s) { s.rs[58] = 0x201; }));     // LESS
    CHECK(refused([](State & s) { s.rs[125] = 1; }));        // stencil
    CHECK(refused([](State & s) { s.rs[57] = 0x204; }));     // ZFUNC GREATER
    CHECK(refused([](State & s) { s.tss[0][28] = 1; }));     // the bump map's coordinates are not set 0
    CHECK(refused([](State & s) { s.tss[1][28] = 0; }));
    CHECK(refused([](State & s) { s.tss[0][21] = 2; }));     // a texture transform
    CHECK(refused([](State & s) { s.tss[1][21] = 2; }));
    CHECK(refused([](State & s) { s.tss[1][12] = 4; s.tss[1][14] = 1; s.tss[1][15] = 0; }));   // current * diffuse
    // the same on stage 2, after a stage 1 that passes the colour on
    CHECK(refused([](State & s) { s.tss[1][12] = s.tss[2][12] = 4; s.tss[1][14] = 2; s.tss[2][14] = 1; }));
    CHECK(refused([](State & s) { s.tss[1][12] = s.tss[2][12] = 2; s.tss[1][14] = 2; s.tss[2][14] = 0; }));
}

TEST_CASE("alpha test, depth test and stage states the one draw does stand for") {
    auto taken = [](auto change) {
        State s;
        change(s);
        return s.ask() >= 0;
    };
    CHECK(taken([](State & s) { s.rs[60] = 0; s.rs[61] = 255; }));          // no alpha test
    CHECK(taken([](State & s) { s.rs[58] = 0x207; s.rs[61] = 255; }));      // ALWAYS
    CHECK(taken([](State & s) { s.rs[58] = 0x206; s.rs[61] = 128; }));      // GEQUAL the smallest alpha
    CHECK(taken([](State & s) { s.rs[124] = 0; s.rs[57] = 0x204; }));       // no depth test
    CHECK(taken([](State & s) { s.rs[57] = 0x207; }));
    // a second stage that reads the texture it has not got passes the colour on (shaders.cpp)
    CHECK(taken([](State & s) {
        s.tss[1][12] = 4;    // MODULATE texture * current
        s.tss[1][14] = 2;
        s.tss[1][15] = 1;
        s.tss[1][16] = 4;
        s.tss[1][18] = 2;
    }));
    // the game's texture settings 1, 3 and 6 to 8 (MGameGL.cpp, setTextureOps): the alpha is argument 2, the current one
    CHECK(taken([](State & s) {
        s.tss[1][12] = 4;
        s.tss[1][14] = 2;
        s.tss[1][15] = 1;
        s.tss[1][16] = 3;    // SELECTARG2
        s.tss[1][19] = 1;    // CURRENT
    }));
    CHECK(taken([](State & s) {
        s.tss[1][12] = 2;    // SELECTARG1 of the current colour, and of the current alpha
        s.tss[1][14] = 1;
        s.tss[1][16] = 2;
        s.tss[1][18] = 1;
    }));
}

TEST_CASE("a second stage that selects anything but the plain current colour keeps the two draws") {
    auto refused = [](uint32_t op, uint32_t arg1, uint32_t arg2) {
        State s;
        s.tss[1][12] = 4;
        s.tss[1][14] = 2;
        s.tss[1][16] = op;
        s.tss[1][18] = arg1;
        s.tss[1][19] = arg2;
        return s.ask() < 0;
    };
    CHECK(refused(3, 1, 0));       // the diffuse alpha
    CHECK(refused(3, 1, 0x11));    // the complement of the current one
    CHECK(refused(2, 0, 1));
    CHECK(refused(4, 1, 1));       // current * current
}

TEST_CASE("fog keeps the two draws unless it leaves the first quad's colour as it is") {
    auto ask = [](uint32_t table_mode, float start, float end) {
        State s;
        s.rs[82] = 1;
        s.rs[83] = table_mode;
        s.rs[84] = float_bits(start);
        s.rs[85] = float_bits(end);
        return s.ask();
    };
    CHECK(ask(3, 100, 4000) >= 0);   // linear, far off: both quads are in front of it
    CHECK(ask(3, 2.45f, 3) >= 0);
    CHECK(ask(3, 0, 3500) >= 0);     // Kibogaoka's: 0.18 of a step of 255 at the first quad, 2.45 from the eye
    CHECK(ask(3, 0, 1240) < 0);      // 0.504 of a step
    CHECK(ask(3, 0, 1260) >= 0);     // 0.496
    CHECK(ask(3, -10, 4000) < 0);    // 0.79
    CHECK(ask(3, 4000, 0) < 0);      // backwards: the quads are behind its end
    CHECK(ask(3, NAN, 4000) < 0);
    CHECK(ask(3, 0, NAN) < 0);
    CHECK(ask(3, 100, 100) < 0);
    CHECK(ask(0, 100, 4000) < 0);    // fog from the vertex
    CHECK(ask(1, 100, 4000) < 0);    // exponential
}
