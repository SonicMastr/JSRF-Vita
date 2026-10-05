// The register-combiner reference (spec M5 §2.1, M5-D2): each rule on hand-worked inputs.
#include <doctest/doctest.h>
#include <xshader/combiner.h>

#include <cmath>

using namespace xshader::combiner;

namespace {

// An input byte: register, channel (alpha = true), mapping (the XDK's PS_INPUTMAPPING_* value, bits 5-7).
constexpr uint32_t in(uint32_t reg, bool alpha = false, uint32_t mapping = 0x00) {
    return reg | (alpha ? 0x10u : 0u) | mapping;
}
constexpr uint32_t kUnsignedIdentity = 0x00, kUnsignedInvert = 0x20, kExpandNormal = 0x40, kExpandNegate = 0x60,
                   kHalfbiasNormal = 0x80, kHalfbiasNegate = 0xA0, kSignedIdentity = 0xC0, kSignedNegate = 0xE0;

constexpr uint32_t inputs(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    return (a << 24) | (b << 16) | (c << 8) | d;
}
// An output word: CD, AB and sum/mux destinations, then the flags byte (XDK PS_COMBINEROUTPUTS).
constexpr uint32_t outputs(uint32_t ab, uint32_t cd, uint32_t sum, uint32_t flags = 0) {
    return (flags << 12) | (sum << 8) | (ab << 4) | cd;
}
constexpr uint32_t kCdDot = 0x01, kAbDot = 0x02, kMux = 0x04, kBias = 0x08, kShiftLeft1 = 0x10,
                   kShiftLeft1Bias = 0x18, kShiftLeft2 = 0x20, kShiftRight1 = 0x30, kCdBlueToAlpha = 0x40,
                   kAbBlueToAlpha = 0x80;

Vec4 v(float r, float g, float b, float a) {
    Vec4 x;
    x.r = r;
    x.g = g;
    x.b = b;
    x.a = a;
    return x;
}

void check(const Vec4& got, const Vec4& want) {
    CHECK(got.r == doctest::Approx(want.r).epsilon(1e-5));
    CHECK(got.g == doctest::Approx(want.g).epsilon(1e-5));
    CHECK(got.b == doctest::Approx(want.b).epsilon(1e-5));
    CHECK(got.a == doctest::Approx(want.a).epsilon(1e-5));
}

// One general stage writing R0 = A*B on RGB and alpha, no final combiner (the fixed-function default outputs R0).
Config one_stage(uint32_t rgb_in, uint32_t rgb_out, uint32_t alpha_in, uint32_t alpha_out) {
    Config c;
    c.stage_count = 1;
    c.rgb_inputs[0] = rgb_in;
    c.rgb_outputs[0] = rgb_out;
    c.alpha_inputs[0] = alpha_in;
    c.alpha_outputs[0] = alpha_out;
    c.texture_modes = kModeProject2D;
    return c;
}

}  // namespace

TEST_CASE("combiner: D3DCOLOR constants and texture modes") {
    check(from_d3dcolor(0x80FF0040), v(1.0f, 0.0f, 64.0f / 255.0f, 128.0f / 255.0f));
    CHECK(texture_mode(0x8421, 0) == 1);
    CHECK(texture_mode(0x8421, 1) == 1);
    CHECK(texture_mode(0x8421, 3) == 1);
    CHECK(texture_mode(0x00C1, 0) == kModeProject2D);
    CHECK(texture_mode(0x00C1, 1) == kModeBumpEnvMap);
}

TEST_CASE("combiner: the eight input mappings, on R0 = A*1 with A = T0") {
    // B is ZERO with UNSIGNED_INVERT = 1, so R0.rgb = mapping(T0.rgb).
    const float x = 0.25f;
    const struct { uint32_t mapping; float expected; } cases[] = {
        {kUnsignedIdentity, 0.25f}, {kUnsignedInvert, 0.75f},  {kExpandNormal, -0.5f},  {kExpandNegate, 0.5f},
        {kHalfbiasNormal, -0.25f},  {kHalfbiasNegate, 0.25f},  {kSignedIdentity, 0.25f}, {kSignedNegate, -0.25f},
    };
    for (const auto& c : cases) {
        // R0 = mapping(T0) * 1, halved by SHIFTRIGHT_1 so every result fits; the final combiner adds 0.5
        // (D = C0, A = ZERO so the lerp gives C = R0), keeping negative results above the colour buffer's 0.
        Config cfg = one_stage(inputs(in(kT0, false, c.mapping), in(kZero, false, kUnsignedInvert), 0, 0),
                               outputs(kR0, 0, 0, kShiftRight1), 0, 0);
        cfg.final_c0 = v(0.5f, 0.5f, 0.5f, 0.5f);
        cfg.final_abcd = inputs(in(kZero), in(kZero), in(kR0, false, kSignedIdentity), in(kC0));
        cfg.final_efg = inputs(in(kZero), in(kZero), in(kC0, true), 0);
        Inputs i;
        i.t[0] = v(x, x, x, 1.0f);
        const Vec4 out = run(cfg, i);
        CHECK_MESSAGE(out.r == doctest::Approx(0.5f + c.expected / 2.0f), "mapping ", c.mapping);
    }
}

TEST_CASE("combiner: mapping of a negative register value") {
    // UNSIGNED_IDENTITY clamps below at 0; UNSIGNED_INVERT clamps to [0, 1] first.
    Config cfg = one_stage(inputs(in(kT0, false, kSignedNegate), in(kZero, false, kUnsignedInvert), 0, 0),
                           outputs(kR0, 0, 0), 0, 0);
    // Stage 1: R1 = UNSIGNED_IDENTITY(R0) * 1 and R0 = UNSIGNED_INVERT(R0) * 1 (both read R0 = -0.4).
    cfg.stage_count = 2;
    cfg.rgb_inputs[1] = inputs(in(kR0), in(kZero, false, kUnsignedInvert), in(kR0, false, kUnsignedInvert),
                               in(kZero, false, kUnsignedInvert));
    cfg.rgb_outputs[1] = outputs(kR1, kR0, 0);
    // Final: rgb = R1 + R0 (D = R1, A = 0 so lerp gives C = R0).
    cfg.final_abcd = inputs(in(kZero), in(kZero), in(kR0), in(kR1));
    Inputs i;
    i.t[0] = v(0.4f, 0.4f, 0.4f, 1.0f);
    const Vec4 out = run(cfg, i);
    CHECK(out.r == doctest::Approx(0.0f + 1.0f));   // max(-0.4, 0) = 0; 1 - clamp(-0.4) = 1
}

TEST_CASE("combiner: products, dot products, sum and the output mappings") {
    Inputs i;
    i.t[0] = v(0.5f, 0.25f, 1.0f, 1.0f);
    i.t[1] = v(0.5f, 1.0f, 0.5f, 0.5f);
    i.v0 = v(0.2f, 0.4f, 0.6f, 0.8f);

    SUBCASE("sum of AB and CD, with each output mapping") {
        // sum = T0*T1 + V0*1 per channel: (0.25+0.2, 0.25+0.4, 0.5+0.6) = (0.45, 0.65, 1.1).
        const struct { uint32_t flag; float r, g, b; } cases[] = {
            {0, 0.45f, 0.65f, 1.0f},                 // identity, then clamped to [-1, 1] and the colour buffer to 1
            {kBias, 0.0f, 0.15f, 0.6f},              // x - 0.5 (negative stays at the [-1,1] clamp; buffer clamps 0)
            {kShiftLeft1, 0.9f, 1.0f, 1.0f},         // x * 2, clamped to 1
            {kShiftLeft1Bias, 0.0f, 0.3f, 1.0f},     // (x - 0.5) * 2
            {kShiftRight1, 0.225f, 0.325f, 0.55f},   // x / 2
        };
        for (const auto& c : cases) {
            Config cfg = one_stage(inputs(in(kT0), in(kT1), in(kV0), in(kZero, false, kUnsignedInvert)),
                                   outputs(0, 0, kR0, c.flag), 0, 0);
            const Vec4 out = run(cfg, i);
            CHECK(out.r == doctest::Approx(c.r));
            CHECK(out.g == doctest::Approx(c.g));
            CHECK(out.b == doctest::Approx(c.b));
        }
    }
    SUBCASE("AB dot product, broadcast to the three channels, with blue-to-alpha") {
        // dot(T0.rgb, T1.rgb) = 0.25 + 0.25 + 0.5 = 1.0; blue-to-alpha copies ab.b into R0.a.
        Config cfg = one_stage(inputs(in(kT0), in(kT1), 0, 0), outputs(kR0, 0, 0, kAbDot | kAbBlueToAlpha), 0, 0);
        check(run(cfg, i), v(1.0f, 1.0f, 1.0f, 1.0f));
    }
    SUBCASE("CD dot product into R1, AB product into R0") {
        // R0 = T0*T1 = (0.25, 0.25, 0.5); R1 = dot(V0, T0) = 0.1 + 0.1 + 0.6 = 0.8. Output R0 + R1.
        Config cfg = one_stage(inputs(in(kT0), in(kT1), in(kV0), in(kT0)), outputs(kR0, kR1, 0, kCdDot), 0, 0);
        cfg.final_abcd = inputs(in(kZero), in(kZero), in(kR0), in(kR1));
        const Vec4 out = run(cfg, i);
        CHECK(out.r == doctest::Approx(1.0f));   // 0.25 + 0.8 = 1.05, clamped
        CHECK(out.g == doctest::Approx(1.0f));
        CHECK(out.b == doctest::Approx(1.0f));
    }
}

TEST_CASE("combiner: mux picks CD when R0.a selects it, by MSB or by bit 0") {
    Inputs i;
    i.t[0] = v(0.0f, 0.0f, 0.0f, 0.6f);   // R0.a starts as T0.a = 0.6 (stage 0's mode is not NONE)
    i.t[1] = v(0.1f, 0.1f, 0.1f, 1.0f);   // AB = T1
    i.t[2] = v(0.9f, 0.9f, 0.9f, 1.0f);   // CD = T2
    Config cfg = one_stage(inputs(in(kT1), in(kZero, false, kUnsignedInvert), in(kT2), in(kZero, false, kUnsignedInvert)),
                           outputs(0, 0, kR1, kMux), 0, 0);
    cfg.final_abcd = inputs(in(kZero), in(kZero), in(kZero), in(kR1));
    cfg.mux_msb = true;
    CHECK(run(cfg, i).r == doctest::Approx(0.9f));   // 0.6 >= 0.5: CD
    i.t[0].a = 0.4f;
    CHECK(run(cfg, i).r == doctest::Approx(0.1f));   // AB
    cfg.mux_msb = false;                              // LSB: uint(R0.a * 255) & 1
    i.t[0].a = 3.0f / 255.0f;
    CHECK(run(cfg, i).r == doctest::Approx(0.9f));
    i.t[0].a = 2.0f / 255.0f;
    CHECK(run(cfg, i).r == doctest::Approx(0.1f));
}

TEST_CASE("combiner: R0.a starts at T0.a, or at 1 when stage 0 has no texture") {
    Inputs i;
    i.t[0] = v(0.0f, 0.0f, 0.0f, 0.25f);
    Config cfg = one_stage(0, 0, 0, 0);   // a stage that writes nothing
    CHECK(run(cfg, i).a == doctest::Approx(0.25f));
    cfg.texture_modes = kModeNone;
    CHECK(run(cfg, i).a == doctest::Approx(1.0f));
}

TEST_CASE("combiner: stage results are written after both halves read, and clamped to [-1, 1]") {
    // RGB: R0 = T0 * 1; alpha: R0.a = R0.b (the blue channel of R0 as it was before this stage, = 0).
    Inputs i;
    i.t[0] = v(0.5f, 0.5f, 0.5f, 0.75f);
    Config cfg = one_stage(inputs(in(kT0), in(kZero, false, kUnsignedInvert), 0, 0), outputs(kR0, 0, 0),
                           inputs(in(kR0, false), in(kZero, true, kUnsignedInvert), 0, 0), outputs(kR0, 0, 0));
    check(run(cfg, i), v(0.5f, 0.5f, 0.5f, 0.0f));
}

TEST_CASE("combiner: constants, shared or per stage") {
    Inputs i;
    Config cfg = one_stage(inputs(in(kC0), in(kZero, false, kUnsignedInvert), 0, 0), outputs(kR0, 0, 0), 0, 0);
    cfg.stage_count = 2;
    cfg.rgb_inputs[1] = inputs(in(kR0), in(kZero, false, kUnsignedInvert), in(kC0), in(kZero, false, kUnsignedInvert));
    cfg.rgb_outputs[1] = outputs(0, 0, kR0);
    cfg.c0[0] = v(0.25f, 0.25f, 0.25f, 0.0f);
    cfg.c0[1] = v(0.5f, 0.5f, 0.5f, 0.0f);
    CHECK(run(cfg, i).r == doctest::Approx(0.5f));    // shared: stage 1 reads c0[0] too
    cfg.unique_c0 = true;
    CHECK(run(cfg, i).r == doctest::Approx(0.75f));   // unique: stage 1 reads c0[1]
}

TEST_CASE("combiner: the final combiner and its extra inputs") {
    Inputs i;
    i.v0 = v(0.2f, 0.2f, 0.2f, 1.0f);
    i.v1 = v(0.3f, 0.3f, 0.3f, 0.0f);
    i.t[0] = v(0.5f, 0.5f, 0.5f, 0.5f);
    Config cfg = one_stage(inputs(in(kT0), in(kZero, false, kUnsignedInvert), 0, 0), outputs(kR0, 0, 0), 0, 0);
    SUBCASE("rgb = D + lerp(C, B, A), alpha = G") {
        // A = T0 (0.5), B = V0, C = R0 (0.5), D = 0: 0.5*0.2 + 0.5*0.5 = 0.35. G = V0.a = 1.
        cfg.final_abcd = inputs(in(kT0), in(kV0), in(kR0), in(kZero));
        cfg.final_efg = inputs(0, 0, in(kV0, true), 0);
        check(run(cfg, i), v(0.35f, 0.35f, 0.35f, 1.0f));
    }
    SUBCASE("E*F and V1 + R0") {
        // D = EF = T0*V0 = 0.1; C = V1R0 = 0.3 + 0.5 = 0.8 (A = 0). rgb = 0.9.
        cfg.final_abcd = inputs(in(kZero), in(kZero), in(kV1R0Sum), in(kEFProd));
        cfg.final_efg = inputs(in(kT0), in(kV0), in(kZero, true, kUnsignedInvert), 0);
        check(run(cfg, i), v(0.9f, 0.9f, 0.9f, 1.0f));
        // COMPLEMENT_R0 (0x20): V1 + (1 - R0) = 0.3 + 0.5; COMPLEMENT_V1 (0x40): (1 - V1) + R0 = 0.7 + 0.5 = 1.2 ->
        // with CLAMP_SUM (0x80) 1.0, plus EF 0.1 -> 1.1, clamped by the colour buffer.
        cfg.final_efg = inputs(in(kT0), in(kV0), in(kZero, true, kUnsignedInvert), 0x40 | 0x80);
        CHECK(run(cfg, i).r == doctest::Approx(1.0f));
    }
    SUBCASE("the fixed-function default when the final inputs are zero (spec M5-D4)") {
        check(run(cfg, i), v(0.5f, 0.5f, 0.5f, 0.5f));      // R0
        cfg.specular_enable = true;
        check(run(cfg, i), v(0.8f, 0.8f, 0.8f, 0.5f));      // R0 + V1
        cfg.fog_enable = true;
        cfg.fog_color = v(0.0f, 0.0f, 1.0f, 0.0f);
        i.fog = 0.25f;                                      // a quarter of the colour, three quarters fog
        const Vec4 out = run(cfg, i);
        CHECK(out.r == doctest::Approx(0.2f));
        CHECK(out.b == doctest::Approx(0.2f + 0.75f));
    }
}

TEST_CASE("combiner: the game's cel-shading chain, worked by hand") {
    // The structure of the game's 6-stage pixel shader (spec M5 §1 census, PS0): R0 = V0*T0, R1 = V0*T1,
    // R0 = lerp(R0, T2, R1.a), R1 = V0*T3, R0 = lerp(R0, T3, R1.a) ... (stages 0-4 of it).
    Config cfg;
    cfg.stage_count = 5;
    cfg.mux_msb = cfg.unique_c0 = cfg.unique_c1 = true;
    cfg.texture_modes = 0x8421;   // four PROJECT2D stages
    const uint32_t rgb_in[5] = {0xC4C80000, 0xC1CA0000, 0x1DCACC3D, 0xC1CB0000, 0x1DCBCC3D};
    const uint32_t rgb_out[5] = {0x000000C0, 0x000000D0, 0x00000C00, 0x000000D0, 0x00000C00};
    const uint32_t alpha_in[5] = {0xD4D81010, 0xD1DA1010, 0, 0xD1DB1010, 0};
    const uint32_t alpha_out[5] = {0x000000C0, 0x000000D0, 0, 0x000000D0, 0};
    for (int s = 0; s < 5; ++s) {
        cfg.rgb_inputs[s] = rgb_in[s];
        cfg.rgb_outputs[s] = rgb_out[s];
        cfg.alpha_inputs[s] = alpha_in[s];
        cfg.alpha_outputs[s] = alpha_out[s];
    }
    cfg.c0[1] = v(1.0f, 1.0f, 1.0f, 1.0f);   // stage 1's c0: C0 * T2 into R1 (0xC1 = C0 signed, 0xCA = T2 signed)
    cfg.c0[3] = v(1.0f, 1.0f, 1.0f, 1.0f);
    Inputs i;
    i.v0 = v(0.8f, 0.6f, 0.4f, 1.0f);
    i.t[0] = v(0.5f, 0.5f, 0.5f, 1.0f);
    i.t[2] = v(1.0f, 0.0f, 0.0f, 0.5f);
    i.t[3] = v(0.0f, 0.0f, 1.0f, 0.0f);
    // Stage 0: R0 = V0*T0 = (0.4, 0.3, 0.2), R0.a = V0.a*T0.a = 1.
    // Stage 1: R1 = C0*T2 = (1, 0, 0), R1.a = C0.a*T2.a = 0.5.
    // Stage 2: R0 = R1.a*T2 + (1-R1.a)*R0 = 0.5*(1,0,0) + 0.5*(0.4,0.3,0.2) = (0.7, 0.15, 0.1).
    // Stage 3: R1 = C0*T3 = (0, 0, 1), R1.a = T3.a = 0.
    // Stage 4: R0 = R1.a*T3 + (1-R1.a)*R0 = R0 (unchanged).
    const Vec4 out = run(cfg, i);
    check(out, v(0.7f, 0.15f, 0.1f, 1.0f));
}

TEST_CASE("combiner: BUMPENVMAP offsets") {
    // Blue 0.5 -> byte 127.5 -> 127.5/127 ~ 1.0039; green 0 -> 0. Identity matrix scaled by 0.1.
    Vec4 texel = v(0.0f, 0.0f, 128.0f / 255.0f, 0.0f);   // byte 128 -> (128-256)/127 = -1.0079
    const float m[4] = {0.1f, 0.0f, 0.0f, 0.1f};
    float du = 0, dv = 0;
    bump_offset(texel, m, du, dv);
    CHECK(du == doctest::Approx(-0.1f * 128.0f / 127.0f));
    CHECK(dv == doctest::Approx(0.0f));
    texel = v(0.0f, 64.0f / 255.0f, 0.0f, 0.0f);   // green 64 -> 64/127 into dv through M11 and du through M10
    const float m2[4] = {0.0f, 0.0f, 0.5f, 0.25f};   // u' += M10*dv, v' += M11*dv
    bump_offset(texel, m2, du, dv);
    CHECK(du == doctest::Approx(0.5f * 64.0f / 127.0f));
    CHECK(dv == doctest::Approx(0.25f * 64.0f / 127.0f));
}

TEST_CASE("combiner: a Config from the definition words (spec M5-D3)") {
    uint32_t w[57] = {};
    w[0] = 0x11111111;   // alpha inputs[0]
    w[8] = 0x22222222;   // final ABCD
    w[9] = 0x33333333;   // final EFG
    w[10] = 0xFF000000;  // c0[0]: alpha 1
    w[18 + 2] = 0x0000FF00;   // c1[2]: green
    w[26] = 0x44;        // alpha outputs[0]
    w[34 + 7] = 0x55;    // rgb inputs[7]
    w[43] = 0x00FF0000;  // final c0: red
    w[44] = 0x000000FF;  // final c1: blue
    w[45 + 1] = 0x66;    // rgb outputs[1]
    w[53] = 0x00011105;  // 5 stages, MUX_MSB | UNIQUE_C0 | UNIQUE_C1
    const Config c = from_definition_words(w, 0x8421);
    CHECK(c.stage_count == 5);
    CHECK(c.mux_msb);
    CHECK(c.unique_c0);
    CHECK(c.unique_c1);
    CHECK(c.alpha_inputs[0] == 0x11111111u);
    CHECK(c.final_abcd == 0x22222222u);
    CHECK(c.final_efg == 0x33333333u);
    CHECK(c.c0[0].a == doctest::Approx(1.0f));
    CHECK(c.c1[2].g == doctest::Approx(1.0f));
    CHECK(c.alpha_outputs[0] == 0x44u);
    CHECK(c.rgb_inputs[7] == 0x55u);
    CHECK(c.final_c0.r == doctest::Approx(1.0f));
    CHECK(c.final_c1.b == doctest::Approx(1.0f));
    CHECK(c.rgb_outputs[1] == 0x66u);
    CHECK(c.texture_modes == 0x8421u);
}
