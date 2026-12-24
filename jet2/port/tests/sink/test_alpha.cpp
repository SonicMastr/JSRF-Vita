#include <algorithm>
#include <cstdio>
#include <limits>
#include <string>
#include <vector>

#include "alpha.h"
#include "shot.h"
#include "doctest.h"

using namespace jet2::gxm;

namespace {
// The shape Jet2's TextureStages writes: two textures modulated into the diffuse, then the test.
std::string pixel(const std::string& first, const std::string& second, const char* test = "a > r",
                  const std::string& prefix = "") {
    return prefix + "float4 main(V2P i) : SV_Target {\n\tfloat4 t0 = float4(1, 1, 1, 1);\n\tt0 = Fetch0((i.t0).xy);\n"
           "\tfloat4 t1 = float4(1, 1, 1, 1);\n\tfloat4 current = v0, temporary = 0;\n\t{\n\t\tfloat4 colour = t0 * v0;\n"
           "\t\tfloat4 alpha = " + first + ";\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n\t{\n"
           "\t\tfloat4 alpha = " + second + ";\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
           "\tfloat4 result = current;\n\t{\n\t\tif (!(" + test + ")) discard;\n\t}\n\treturn result;\n}\n";
}

// The shape Jet2's register combiners write (shaders.cpp): the textures, r0 with texture 0's alpha, then a block a
// combiner stage, each with its alpha product `aab` and the registers it writes. `stages` holds the blocks' lines.
std::string combiner(const std::string& stages, const char* test = "a > r") {
    return "float4 main(V2P i) : SV_Target {\n\tfloat4 zero = 0, v0 = i.d0, v1 = i.d1;\n"
           "\tfloat4 t0 = float4(0, 0, 0, 1);\n\tt0 = Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy);\n"
           "\tfloat4 t1 = float4(0, 0, 0, 1);\n\tt1 = Fetch1((i.t1).xy / (i.t1).w * textureScale[1].xy);\n"
           "\tfloat4 t2 = float4(0, 0, 0, 1);\n\tt2 = Fetch2((i.t2).xy / (i.t2).w * textureScale[2].xy);\n"
           "\tfloat4 t3 = float4(0, 0, 0, 1);\n\tt3 = float4(1, 1, 1, 1);\n"
           "\tfloat4 r0 = float4(0, 0, 0, 1), r1 = float4(0, 0, 0, 0);\n\tr0.a = t0.a;\n"
           "\tfloat4 c0, c1, v1r0 = 0, efProduct = 0;\n" + stages +
           "\tfloat4 result = r0;\n\t{\n\t\tint a = (int)round(saturate(result.a) * 255), r = (int)alphaReference.x;\n"
           "\t\tif (!(" + test + ")) discard;\n\t}\n\treturn result;\n}\n";
}
// One stage: its alpha product and the lines that write registers.
std::string stage(const std::string& product, const std::string& writes) {
    return "\t{\n\t\tc0 = constant0[0];\n\t\tfloat3 cab = (v0.rgb) * (t0.rgb);\n\t\tfloat aab = " + product +
           ";\n\t\tfloat acd = saturate(zero.a) * saturate(zero.a);\n\t\tfloat asum = aab + acd;\n" + writes + "\t}\n";
}
const char* const kWritesR0 = "\t\tr0.rgb = clamp(cab, -1, 1);\n\t\tr0.a = clamp(aab, -1, 1);\n";
const char* const kColourOnly = "\t\tr0.rgb = clamp(csum, -1, 1);\n";
}  // namespace

TEST_CASE("alpha: the formula of a register combiner program is r0's alpha, a product of registers") {
    // the title's characters (ps_e891d9455b4ff8d3): r0.a = v0.a * t0.a, r1.a from a constant, colour stages after
    const AlphaFormula body = alpha_formula(combiner(
        stage("(v0.a) * (t0.a)", kWritesR0) +
        stage("(c0.a) * (t2.a)", "\t\tr1.rgb = clamp(cab, -1, 1);\n\t\tr1.a = clamp(aab, -1, 1);\n") +
        stage("saturate(zero.b) * saturate(zero.b)", kColourOnly)));
    REQUIRE(body.known);
    CHECK(body.texture[0] == 1);
    CHECK(body.texture[1] == 0);
    CHECK(body.texture[2] == 0);
    CHECK(body.vertex == 1);
    CHECK(body.factor == 0);
    CHECK_FALSE(body.keeps_equal);
    CHECK((body.plain & 1) != 0);   // texture 0 is read at its own coordinate set (region.h)

    // no stage writes r0's alpha: texture 0's
    const AlphaFormula untouched = alpha_formula(combiner(stage("saturate(zero.b) * saturate(zero.b)", kColourOnly)));
    REQUIRE(untouched.known);
    CHECK(untouched.texture[0] == 1);
    CHECK(untouched.vertex == 0);

    // a stage reads the registers as they were before it: r0 = (v0 * t0), then r0 = r0 * t1
    const AlphaFormula chain =
        alpha_formula(combiner(stage("(v0.a) * (t0.a)", kWritesR0) + stage("(r0.a) * (t1.a)", kWritesR0)));
    REQUIRE(chain.known);
    CHECK(chain.texture[0] == 1);
    CHECK(chain.texture[1] == 1);
    CHECK(chain.vertex == 1);

    // 1 - zero is 1: the other factor passes through
    const AlphaFormula passed = alpha_formula(combiner(stage("(t1.a) * (1 - saturate(zero.a))", kWritesR0)));
    REQUIRE(passed.known);
    CHECK(passed.texture[0] == 0);
    CHECK(passed.texture[1] == 1);

    // a texture register a stage wrote carries what was written
    const AlphaFormula rewritten = alpha_formula(combiner(
        stage("(v0.a) * (t0.a)", "\t\tt0.a = clamp(aab, -1, 1);\n") + stage("(t0.a) * (v0.a)", kWritesR0)));
    REQUIRE(rewritten.known);
    CHECK(rewritten.texture[0] == 1);
    CHECK(rewritten.vertex == 2);

    CHECK(alpha_formula(combiner(stage("(v0.a) * (t0.a)", kWritesR0), "a >= r")).keeps_equal);

    // what proves nothing: a constant, the specular colour, a sum, r1 before it is written, another channel, a
    // complement, a comparison the proof does not cover
    CHECK_FALSE(alpha_formula(combiner(stage("(c0.a) * (t3.a)", kWritesR0))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(v1.a) * (t2.a)", kWritesR0))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(v0.a) * (t0.a)", "\t\tr0.a = clamp(asum, -1, 1);\n"))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(t2.a) * (r1.a)", kWritesR0))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(v0.a) * (t0.b)", kWritesR0))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(v0.a) * (1 - saturate(t0.a))", kWritesR0))).known);
    CHECK_FALSE(alpha_formula(combiner(stage("(v0.a) * (t0.a)", kWritesR0), "a < r")).known);
    // r1's alpha taken from its blue, then multiplied into r0
    CHECK_FALSE(alpha_formula(combiner(stage("saturate(zero.b) * saturate(zero.b)", "\t\tr1.a = r1.b;\n") +
                                       stage("(t2.a) * (r1.a)", kWritesR0)))
                    .known);
    // a register written whole, in a form the reading does not know
    CHECK_FALSE(alpha_formula(combiner(stage("(v0.a) * (t0.a)", "\t\tr0 = lerp(t0, t1, v0.a);\n"))).known);
}

TEST_CASE("alpha: the formula of texture stages") {
    const AlphaFormula f = alpha_formula(pixel("t0 * v0", "current * textureFactor * 2"));
    REQUIRE(f.known);
    CHECK(f.texture[0] == 1);
    CHECK(f.vertex == 1);
    CHECK(f.factor == 1);
    CHECK_FALSE(f.keeps_equal);
    CHECK(alpha_formula(pixel("t0", "current", "a >= r")).keeps_equal);
    CHECK_FALSE(alpha_formula(pixel("t0 + v0", "current")).known);
    CHECK_FALSE(alpha_formula(pixel("lerp(v0, t1, v0.a)", "current")).known);
    CHECK_FALSE(alpha_formula(pixel("(1 - t0) * v0", "current")).known);
    CHECK_FALSE(alpha_formula(pixel("t0", "current", "a < r")).known);
    // a sum that is overwritten does not matter
    CHECK(alpha_formula(pixel("t0 + v0", "t0")).known);
    // a texture without alpha gives 1
    const AlphaFormula opaque = alpha_formula(pixel(
        "t0 * v0", "current", "a > r", "float4 Fetch0(float2 uv) { return float4(FetchRaw0(uv).rgb, 1); }\n"));
    CHECK(opaque.known);
    CHECK(opaque.texture[0] == 0);
    CHECK_FALSE(alpha_formula("float4 main(V2P i) : SV_Target { r0.a = 1; if (!(a > r)) discard; }").known);
}

TEST_CASE("alpha: texels of alpha 0 are counted per format") {
    const std::vector<uint8_t> bgra = {0, 0, 0, 0, 0, 0, 0, 100};
    CHECK(zero_alpha_texels(gpu::FORMAT_BGRA8, bgra.data(), 2, 1, 8) == 1);
    const uint8_t hole[] = {1, 0, 2, 0, 0x03, 0x00, 0x00, 0x00};
    CHECK(zero_alpha_texels(gpu::FORMAT_BC1, hole, 4, 4, 8) == 1);
    std::vector<uint8_t> bc2(16, 0xFF);
    bc2[0] = 0xF0;
    CHECK(zero_alpha_texels(gpu::FORMAT_BC2, bc2.data(), 4, 4, 16) == 1);
    std::vector<uint8_t> bc3(16, 0);
    bc3[0] = 100;
    bc3[1] = 200;
    bc3[2] = 6;
    CHECK(zero_alpha_texels(gpu::FORMAT_BC3, bc3.data(), 4, 4, 16) == 1);
}

TEST_CASE("alpha: the test passes only with the whole product away from zero") {
    AlphaFormula f;
    f.known = true;
    f.texture[0] = 1;
    f.vertex = 1;
    AlphaBounds b;
    b.texture[0] = 1;
    b.vertex = 1;
    CHECK(prove_alpha_test(f, b, 0) == AlphaDecision::kRemovedOpaque);
    b.texture[0] = 0;
    CHECK(prove_alpha_test(f, b, 0) == AlphaDecision::kKeptTexture);
    b.texture[0] = 1.0f / 255;
    b.vertex = 1.0f / 255;   // both above zero, the product rounds to zero
    CHECK(prove_alpha_test(f, b, 0) == AlphaDecision::kKeptVertex);
    b.vertex = -1;
    CHECK(prove_alpha_test(f, b, 0) == AlphaDecision::kKeptVertex);
    b.texture[0] = b.vertex = 1;
    CHECK(prove_alpha_test(f, b, 254) == AlphaDecision::kRemovedOpaque);
    CHECK(prove_alpha_test(f, b, 255) != AlphaDecision::kRemovedOpaque);
    CHECK(prove_alpha_test(AlphaFormula(), b, 0) == AlphaDecision::kKeptFormula);
}

TEST_CASE("alpha: the blends that ignore a fragment of alpha 0") {
    gpu::State s{};
    s.blendEnable = 1;
    s.srcColour = gpu::BLEND_SRC_ALPHA;
    s.dstColour = gpu::BLEND_INV_SRC_ALPHA;
    s.srcAlpha = gpu::BLEND_SRC_ALPHA;
    s.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    s.depthEnable = 1;
    CHECK(zero_alpha(s, true) == ZeroAlpha::kChangesNothing);
    s.dstColour = gpu::BLEND_ONE;
    CHECK(zero_alpha(s, true) == ZeroAlpha::kChangesNothing);
    s.depthWrite = 1;
    CHECK(zero_alpha(s, true) == ZeroAlpha::kWritesDepthOrStencil);
    CHECK(zero_alpha(s, false) == ZeroAlpha::kChangesNothing);
    s.depthWrite = 0;
    s.dstAlpha = gpu::BLEND_ZERO;   // would write alpha 0
    CHECK(zero_alpha(s, true) == ZeroAlpha::kBlendFactors);
    s.dstAlpha = gpu::BLEND_ONE;
    s.srcColour = gpu::BLEND_ONE;
    CHECK(zero_alpha(s, true) == ZeroAlpha::kBlendFactors);
}

TEST_CASE("alpha: the measurement switch for a blended draw's test has two names") {
    CHECK(blended_test_named("keep-blended") == BlendedTest::kKeep);
    CHECK(blended_test_named("drop-blended") == BlendedTest::kDrop);
    CHECK(blended_test_named("keep") == BlendedTest::kRules);    // every program's test: another switch
    CHECK(blended_test_named("check") == BlendedTest::kRules);
    CHECK(blended_test_named(nullptr) == BlendedTest::kRules);
}

TEST_CASE("alpha: where the diffuse alpha of a vertex program comes from") {
    const std::string lit = "float4 v3 = i.a3;\nfloat4 md = materialDiffuse;\no.d0 = saturate(float4(diffuse, md.a));\n";
    CHECK(vertex_alpha(lit).kind == VertexAlpha::kConstant);
    CHECK(vertex_alpha(lit).offset == 844);
    CHECK(vertex_alpha("float4 v3 = i.a3;\n\to.d0 = v3;\n").kind == VertexAlpha::kAttribute);
    CHECK(vertex_alpha("float4 v3 = defaults[3];\n\to.d0 = v3;\n").offset == 64 + 48 + 12);
    const std::string program =
        "float4 A = (r2.xyzw), B = (v0.xyzw), C = (c[97].xyzw);\nfloat4 M = A;\nfloat4 L = C;\noD0.xyzw = L.xyzw;\n"
        "o.d0 = saturate(oD0);\n";
    CHECK(vertex_alpha(program).kind == VertexAlpha::kConstant);
    CHECK(vertex_alpha(program).offset == 320 + 16 * 97 + 12);
    CHECK(vertex_alpha("float4 A = (c[5].xxxx), B = (v0.xyzw), C = (c[97].xyzw);\nfloat4 M = A;\noD0.w = M.w;\n"
                       "o.d0 = saturate(oD0);\n")
              .offset == 320 + 16 * 5);
    // computed, and nothing written
    CHECK(vertex_alpha("float4 A = (r2.xyzw), B = (v0.xyzw), C = (c[97].xyzw);\nfloat4 M = min(A, B);\noD0.w = M.w;\n"
                       "o.d0 = saturate(oD0);\n")
              .kind == VertexAlpha::kUnknown);
    CHECK(vertex_alpha("o.d0 = saturate(oD0);\n").kind == VertexAlpha::kOne);
}

namespace {

// One instruction of a translated vertex program: the three operands, what M is, and the register write.
std::string instruction(const char* a, const char* b, const char* m, const char* write) {
    return std::string("\t{\n\t\tfloat4 A = (") + a + "), B = (" + b + "), C = (v0.xyzw);\n\t\tfloat4 M = " + m +
           ";\n\t\t" + write + "\n\t}\n";
}
const char* const kProgramEnd = "\to.d0 = saturate(oD0);\n";
constexpr uint16_t kC96y = 320 + 16 * 96 + 4, kC97w = 320 + 16 * 97 + 12;

}  // namespace

TEST_CASE("alpha: a diffuse alpha that is the product of two constants") {
    // the character programs: r6.w is a constant's y, and the colour another constant times r6
    const std::string fade = instruction("c[96].yyyy", "v0.xyzw", "A", "r6.w = M.w;");
    const std::string colour = instruction("c[97].xyzw", "r6.xyzw", "Mul(A, B)", "oD0.xyzw = M.xyzw;");
    VertexAlpha alpha = vertex_alpha(fade + colour + kProgramEnd);
    CHECK(alpha.kind == VertexAlpha::kProduct);
    CHECK(alpha.offset == kC97w);
    CHECK(alpha.factor == kC96y);
    // the operands the other way round, and two constants with no register between
    alpha = vertex_alpha(fade + instruction("r6.xyzw", "c[97].xyzw", "Mul(A, B)", "oD0.w = M.w;") + kProgramEnd);
    CHECK(alpha.kind == VertexAlpha::kProduct);
    CHECK(alpha.offset == kC96y);
    CHECK(alpha.factor == kC97w);
    alpha = vertex_alpha(instruction("c[97].xyzw", "c[96].yyyy", "Mul(A, B)", "oD0.xyzw = M.xyzw;") + kProgramEnd);
    CHECK(alpha.kind == VertexAlpha::kProduct);
    CHECK(alpha.factor == kC96y);
    // a write of the register's x, y and z leaves its w; a whole write from a constant replaces it
    const std::string xyz = instruction("v0.xyzw", "c[4].xyzw", "Mul(A, B)", "r6.xyz = M.xyz;");
    CHECK(vertex_alpha(fade + xyz + colour + kProgramEnd).factor == kC96y);
    const std::string whole = instruction("c[5].xyzw", "v0.xyzw", "A", "r6.xyzw = M.xyzw;");
    alpha = vertex_alpha(fade + whole + colour + kProgramEnd);
    CHECK(alpha.kind == VertexAlpha::kProduct);
    CHECK(alpha.factor == 320 + 16 * 5 + 12);
    // a register that holds a constant, copied to the colour, is that constant
    alpha = vertex_alpha(fade + instruction("r6.wwww", "v0.xyzw", "A", "oD0.w = M.w;") + kProgramEnd);
    CHECK(alpha.kind == VertexAlpha::kConstant);
    CHECK(alpha.offset == kC96y);

    // not a product of constants: the register computed after the constant, never written, read at another lane,
    // filled from an attribute; a multiply and add; a constant addressed through a0
    const std::string computed = instruction("r6.wwww", "c[100].zzzz", "min(A, B)", "r6.w = M.w;");
    CHECK(vertex_alpha(fade + computed + colour + kProgramEnd).kind == VertexAlpha::kUnknown);
    CHECK(vertex_alpha(colour + kProgramEnd).kind == VertexAlpha::kUnknown);
    CHECK(vertex_alpha(fade + instruction("c[97].xyzw", "r6.xyzx", "Mul(A, B)", "oD0.xyzw = M.xyzw;") + kProgramEnd)
              .kind == VertexAlpha::kUnknown);
    const std::string attribute = "\tfloat4 v3 = i.a3;\n" + instruction("v3.xyzw", "v0.xyzw", "A", "r6.w = M.w;");
    CHECK(vertex_alpha(attribute + colour + kProgramEnd).kind == VertexAlpha::kUnknown);
    CHECK(vertex_alpha(fade + instruction("c[97].xyzw", "r6.xyzw", "Mul(A, B) + C", "oD0.xyzw = M.xyzw;") +
                       kProgramEnd)
              .kind == VertexAlpha::kUnknown);
    CHECK(vertex_alpha(instruction("c[a0 + 96].yyyy", "v0.xyzw", "A", "r6.w = M.w;") + colour + kProgramEnd).kind ==
          VertexAlpha::kUnknown);
}

TEST_CASE("alpha: the diffuse alpha a draw's vertex constants give") {
    std::vector<float> constants(848, 0.0f);   // 3392 bytes: the defaults and c[0] to c[191], which begins at 320
    const auto set = [&](uint16_t offset, float value) { constants[offset / 4] = value; };
    const uint32_t bytes = static_cast<uint32_t>(constants.size() * sizeof(float));
    const VertexAlpha one{VertexAlpha::kOne};
    const VertexAlpha constant{VertexAlpha::kConstant, 0, kC97w};
    const VertexAlpha product{VertexAlpha::kProduct, 0, kC97w, kC96y};
    CHECK(constant_vertex_alpha(one, nullptr, 0) == 1.0f);
    set(kC97w, 0.5f);
    set(kC96y, 0.25f);
    CHECK(constant_vertex_alpha(constant, constants.data(), bytes) == 0.5f);
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == 0.125f);
    // the program saturates the colour: more than 1 is 1, also when one of the two alone is more
    set(kC96y, 4.0f);
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == 1.0f);
    set(kC97w, 0.125f);
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == 0.5f);
    set(kC97w, 3.0f);
    CHECK(constant_vertex_alpha(constant, constants.data(), bytes) == 1.0f);
    // nothing known: a zero or a negative factor stays what it is, and what cannot be read or is no number is -1
    set(kC97w, 0.0f);
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == 0.0f);
    set(kC97w, -0.5f);
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == -2.0f);
    set(kC97w, std::numeric_limits<float>::infinity());
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == -1.0f);
    set(kC97w, std::numeric_limits<float>::quiet_NaN());
    CHECK(constant_vertex_alpha(product, constants.data(), bytes) == -1.0f);
    CHECK(constant_vertex_alpha(constant, constants.data(), bytes) == -1.0f);
    set(kC97w, 0.5f);
    CHECK(constant_vertex_alpha(product, constants.data(), kC97w + 3) == -1.0f);   // the bytes end inside it
    CHECK(constant_vertex_alpha(product, nullptr, bytes) == -1.0f);
    CHECK(constant_vertex_alpha(VertexAlpha{}, constants.data(), bytes) == -1.0f);
    CHECK(constant_vertex_alpha(VertexAlpha{VertexAlpha::kAttribute, 3, 0}, constants.data(), bytes) == -1.0f);
}

TEST_CASE("alpha: the texels of a block one by one") {
    // BC3 with a0 > a1: eight values. Three bits a texel from byte 2: texel 5 has index 1, the others index 0
    uint8_t bc3[16] = {200, 100};
    bc3[3] = 0x80;   // bit 15
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 5) == 100);
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 4) == 200);
    // a0 <= a1: six values, index 6 is 0 and index 7 is 255
    bc3[0] = 100;
    bc3[1] = 200;
    bc3[2] = 6 | 7 << 3 | 2 << 6;   // texel 0: index 6; texel 1: index 7; texel 2: index 2, of its three bits the low two
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 0) == 0);
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 1) == 255);
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 2) == (4 * 100 + 1 * 200) / 5);
    CHECK(block_texel_alpha(gpu::FORMAT_BC3, bc3, 5) == 200);
    uint8_t smallest = 255;
    for (uint32_t i = 0; i < 16; ++i) smallest = std::min(smallest, block_texel_alpha(gpu::FORMAT_BC3, bc3, i));
    CHECK(smallest == min_alpha_bc3(bc3, 4, 4, 16));
    // BC2: four bits a texel, the low nibble first
    uint8_t bc2[16] = {0x3F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x0F};
    CHECK(block_texel_alpha(gpu::FORMAT_BC2, bc2, 0) == 255);
    CHECK(block_texel_alpha(gpu::FORMAT_BC2, bc2, 1) == 3 * 17);
    CHECK(block_texel_alpha(gpu::FORMAT_BC2, bc2, 15) == 0);
    // BC1: index 3 is transparent in a block of three colours (colour0 <= colour1) only
    uint8_t bc1[8] = {0, 0, 1, 0, 0, 0, 0, 3 << 6};   // texel 15 has index 3
    CHECK(block_texel_alpha(gpu::FORMAT_BC1, bc1, 15) == 0);
    CHECK(block_texel_alpha(gpu::FORMAT_BC1, bc1, 14) == 255);
    bc1[0] = 2;   // colour0 > colour1: four colours
    CHECK(block_texel_alpha(gpu::FORMAT_BC1, bc1, 15) == 255);
}

TEST_CASE("alpha: the smallest alpha of each texture format") {
    const std::vector<uint8_t> bgra = {0, 0, 0, 200, 0, 0, 0, 100, 9, 9, 9, 0, 0, 0, 0, 30, 0, 0, 0, 50, 0, 0, 0, 0};
    CHECK(min_alpha_bgra8(bgra.data(), 2, 2, 12) == 30);   // the third column is padding
    // BC1: four-colour blocks are opaque; three-colour ones only where index 3 is used
    const uint8_t four[] = {2, 0, 1, 0, 0xFF, 0xFF, 0xFF, 0xFF};
    const uint8_t three[] = {1, 0, 2, 0, 0x00, 0x55, 0xAA, 0x00};
    const uint8_t hole[] = {1, 0, 2, 0, 0x00, 0x00, 0x03, 0x00};
    CHECK(min_alpha_bc1(four, 4, 4, 8) == 255);
    CHECK(min_alpha_bc1(three, 4, 4, 8) == 255);
    CHECK(min_alpha_bc1(hole, 4, 4, 8) == 0);
    std::vector<uint8_t> bc2(16, 0xFF);
    CHECK(min_alpha_bc2(bc2.data(), 4, 4, 16) == 255);
    bc2[3] = 0x7F;
    CHECK(min_alpha_bc2(bc2.data(), 4, 4, 16) == 7 * 17);
    std::vector<uint8_t> bc3(16, 0);
    bc3[0] = 200;
    bc3[1] = 100;
    CHECK(min_alpha_bc3(bc3.data(), 4, 4, 16) == 200);   // every index 0
    bc3[0] = 100;
    bc3[1] = 200;
    bc3[2] = 6;   // texel 0 uses index 6: 0 in six-value mode
    CHECK(min_alpha_bc3(bc3.data(), 4, 4, 16) == 0);
}

TEST_CASE("shot: the display's RGBA rows as a top-down BGRA BMP") {
    const uint8_t pixels[] = {1, 2, 3, 0, 4, 5, 6, 0, 99, 99, 99, 99};   // one row of two pixels and padding
    const char* path = "shot_test.bmp";
    REQUIRE(write_bmp(path, pixels, 2, 1, 12));
    std::FILE* file = std::fopen(path, "rb");
    REQUIRE(file != nullptr);
    uint8_t bytes[70] = {};
    const size_t size = std::fread(bytes, 1, sizeof bytes, file);
    std::fclose(file);
    std::remove(path);
    REQUIRE(size == 62);
    CHECK(bytes[0] == 'B');
    CHECK(bytes[25] == 0xFF);   // height -1
    CHECK(std::vector<uint8_t>(bytes + 54, bytes + 62) == std::vector<uint8_t>{3, 2, 1, 255, 6, 5, 4, 255});
}

TEST_CASE("alpha: a blend that copies the source at alpha 1") {
    gpu::State s{};
    s.blendEnable = true;
    s.blendOp = gpu::OP_ADD;
    s.srcColour = s.srcAlpha = gpu::BLEND_SRC_ALPHA;
    s.dstColour = s.dstAlpha = gpu::BLEND_INV_SRC_ALPHA;
    CHECK(blend_copies_at_alpha_one(s));
    s.dstAlpha = gpu::BLEND_ONE;   // the alpha saturates to 1, the source's
    CHECK(blend_copies_at_alpha_one(s));
    s.dstColour = gpu::BLEND_ONE;  // additive: the destination stays in the sum
    CHECK_FALSE(blend_copies_at_alpha_one(s));
    s.dstColour = gpu::BLEND_ZERO;
    s.srcColour = gpu::BLEND_ONE;
    CHECK(blend_copies_at_alpha_one(s));
    s.blendOp = gpu::OP_REV_SUBTRACT;
    CHECK_FALSE(blend_copies_at_alpha_one(s));
    s.blendOp = gpu::OP_ADD;
    s.blendEnable = false;
    CHECK_FALSE(blend_copies_at_alpha_one(s));
}

TEST_CASE("alpha: an output that is exactly 1") {
    AlphaFormula f;
    f.known = true;
    f.texture[0] = 1;
    f.vertex = 1;
    AlphaBounds b;
    b.texture[0] = 1;
    b.vertex = 1;
    CHECK(alpha_is_one(f, b));
    b.texture[0] = 254.0f / 255.0f;
    CHECK_FALSE(alpha_is_one(f, b));
    b.texture[0] = 1;
    b.vertex = -1;
    CHECK_FALSE(alpha_is_one(f, b));
    b.vertex = 1;
    CHECK_FALSE(alpha_is_one(AlphaFormula(), b));
}

// ---- the proof that every fragment fails the test --------------------------------------------------------------------

namespace {
// A formula of the vertex colour^`vertex`, the factor^`factor` and texture 0^`texture`.
AlphaFormula made_of(uint8_t vertex, uint8_t factor = 0, uint8_t texture = 0, bool keeps_equal = false) {
    AlphaFormula f;
    f.known = true;
    f.vertex = vertex;
    f.factor = factor;
    f.texture[0] = texture;
    f.keeps_equal = keeps_equal;
    return f;
}
AlphaInputs inputs(AlphaInput vertex, AlphaInput factor = AlphaInput::kUnknown,
                   AlphaInput texture = AlphaInput::kUnknown) {
    AlphaInputs i;
    i.vertex = vertex;
    i.factor = factor;
    i.texture[0] = texture;
    return i;
}
constexpr AlphaInput kZero = AlphaInput::kZero, kFinite = AlphaInput::kFinite, kUnknown = AlphaInput::kUnknown;
const float kNan = std::numeric_limits<float>::quiet_NaN(), kInf = std::numeric_limits<float>::infinity();
}  // namespace

TEST_CASE("alpha: an input of exactly 0 makes every fragment fail a > r, and a >= r for r of 1 or more") {
    CHECK(every_fragment_fails(made_of(1), inputs(kZero), 0));       // a > 0
    CHECK(every_fragment_fails(made_of(1), inputs(kZero), 255));     // a > r
    CHECK_FALSE(every_fragment_fails(made_of(1, 0, 0, true), inputs(kZero), 0));   // a >= 0 keeps alpha 0
    CHECK(every_fragment_fails(made_of(1, 0, 0, true), inputs(kZero), 1));         // a >= 1
    CHECK(every_fragment_fails(made_of(1, 0, 0, true), inputs(kZero), 128));
    CHECK(every_fragment_fails(made_of(2), inputs(kZero), 0));       // vertex^2
    // a reference that says nothing
    CHECK_FALSE(every_fragment_fails(made_of(1), inputs(kZero), kNan));
    CHECK_FALSE(every_fragment_fails(made_of(1), inputs(kZero), -1));
    // the vertex colour is not 0 everywhere
    CHECK_FALSE(every_fragment_fails(made_of(1), inputs(kFinite), 0));
    CHECK_FALSE(every_fragment_fails(made_of(1), inputs(kUnknown), 0));
    // a formula without the vertex colour: nothing of it is looked at
    CHECK_FALSE(every_fragment_fails(made_of(0, 1), inputs(kZero, kFinite), 0));
    CHECK(every_fragment_fails(made_of(0, 1), inputs(kUnknown, kZero), 0));
    // no input at all: the alpha is 1
    CHECK_FALSE(every_fragment_fails(made_of(0), inputs(kZero, kZero, kZero), 0));
    AlphaFormula unknown = made_of(1);
    unknown.known = false;
    CHECK_FALSE(every_fragment_fails(unknown, inputs(kZero), 0));
}

TEST_CASE("alpha: a product with a texture and the factor fails only where one is 0 and the others are finite") {
    const AlphaFormula all = made_of(1, 1, 1);
    CHECK(every_fragment_fails(all, inputs(kZero, kFinite, kFinite), 0));
    CHECK(every_fragment_fails(all, inputs(kFinite, kZero, kFinite), 0));
    CHECK_FALSE(every_fragment_fails(all, inputs(kFinite, kFinite, kFinite), 0));
    // an input that may be anything, a target's texels or a NaN among them, times 0 need not be 0
    CHECK_FALSE(every_fragment_fails(all, inputs(kZero, kFinite, kUnknown), 0));
    CHECK_FALSE(every_fragment_fails(all, inputs(kZero, kUnknown, kFinite), 0));
    CHECK_FALSE(every_fragment_fails(all, inputs(kUnknown, kZero, kFinite), 0));
    // every unit the formula multiplies counts
    AlphaFormula two = made_of(1, 0, 1);
    two.texture[1] = 1;
    AlphaInputs both = inputs(kZero, kUnknown, kFinite);
    CHECK_FALSE(every_fragment_fails(two, both, 0));
    both.texture[1] = kFinite;
    CHECK(every_fragment_fails(two, both, 0));
}

TEST_CASE("alpha: what a constant and a vertex colour are to the proof") {
    CHECK(alpha_input(0.0f) == kZero);
    CHECK(alpha_input(-0.0f) == kZero);
    CHECK(alpha_input(1.0f / 255) == kFinite);
    CHECK(alpha_input(1.0f) == kFinite);
    CHECK(alpha_input(kNan) == kUnknown);
    CHECK(alpha_input(kInf) == kUnknown);
    CHECK(alpha_input(-1.0f / 255) == kUnknown);
    // kept geometry: the smallest and the largest w of all the vertices; a smallest of -1 marks a NaN
    CHECK(vertex_input(0, 0) == kZero);
    CHECK(vertex_input(-0.0f, 0) == kZero);
    CHECK(vertex_input(0, 1.0f / 255) == kFinite);   // one vertex at 1/255
    CHECK(vertex_input(1, 1) == kFinite);
    CHECK(vertex_input(-1, 0) == kUnknown);
    CHECK(vertex_input(0, kInf) == kUnknown);
    CHECK(vertex_input(0, kNan) == kUnknown);
}

TEST_CASE("alpha: the vertex colour's from the vertex constants") {
    const float constants[] = {0.0f, 0.5f, -0.0f, kNan, 1e-30f, -1.0f, kInf};
    const auto at = [&](VertexAlpha::Kind kind, int offset, int factor = 0) {
        const VertexAlpha from{kind, 0, static_cast<uint16_t>(4 * offset), static_cast<uint16_t>(4 * factor)};
        return constant_vertex_input(from, constants, sizeof constants);
    };
    CHECK(at(VertexAlpha::kConstant, 0) == kZero);
    CHECK(at(VertexAlpha::kConstant, 2) == kZero);   // -0.0
    CHECK(at(VertexAlpha::kConstant, 1) == kFinite);
    CHECK(at(VertexAlpha::kConstant, 3) == kUnknown);
    CHECK(at(VertexAlpha::kConstant, 5) == kUnknown);
    CHECK(at(VertexAlpha::kConstant, 6) == kUnknown);
    CHECK(at(VertexAlpha::kConstant, 7) == kUnknown);   // past the bytes
    CHECK(at(VertexAlpha::kOne, 0) == kFinite);
    CHECK(at(VertexAlpha::kAttribute, 0) == kUnknown);
    CHECK(at(VertexAlpha::kUnknown, 0) == kUnknown);
    CHECK(at(VertexAlpha::kProduct, 0, 1) == kZero);
    CHECK(at(VertexAlpha::kProduct, 1, 0) == kZero);
    CHECK(at(VertexAlpha::kProduct, 0, 3) == kUnknown);   // 0 times a NaN
    CHECK(at(VertexAlpha::kProduct, 1, 1) == kFinite);
    CHECK(at(VertexAlpha::kProduct, 4, 4) == kFinite);    // rounds to 0 here, but neither is 0
}
