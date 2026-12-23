#include <cmath>
#include <string>
#include <vector>

#include "alpha.h"
#include "region.h"
#include "doctest.h"

using namespace jet2::gxm;

namespace {
// 64x64 BGRA8, opaque but for the texel (40, 8): cell column 10, row 2.
AlphaGrid grid_with_one_hole() {
    std::vector<uint8_t> texels(64 * 64 * 4, 255);
    texels[(8 * 64 + 40) * 4 + 3] = 0;
    AlphaGrid grid;
    REQUIRE(build_alpha_grid(grid, gpu::FORMAT_BGRA8, texels.data(), 64, 64, 256));
    return grid;
}
CoordinateBox texels(float u0, float v0, float u1, float v1) { return {u0 / 64, v0 / 64, u1 / 64, v1 / 64, true}; }
}  // namespace

TEST_CASE("region: a grid holds the smallest alpha of each cell") {
    const AlphaGrid grid = grid_with_one_hole();
    CHECK(grid.smallest[2][10] == 0);
    CHECK(grid.smallest[2][9] == 255);
    CHECK(grid.smallest[0][0] == 255);
}

TEST_CASE("region: only a box whose samples can reach the hole sees it") {
    const AlphaGrid grid = grid_with_one_hole();
    const auto at = [&grid](const CoordinateBox& box, bool wrap = false) {
        return region_min_alpha(grid, 64, 64, box, wrap, wrap);
    };
    CHECK(at(texels(0, 0, 30, 30)) == 255);
    CHECK(at(texels(36, 4, 39, 7)) == 0);      // the bilinear neighbour of the hole
    CHECK(at(texels(48, 4, 60, 12)) == 255);
    CHECK(at(texels(0, 20, 64, 60)) == 255);
    // a whole texture further on reads the same texels, clamped ones the edge
    CHECK(at(texels(64 + 36, 4, 64 + 39, 7), true) == 0);
    CHECK(at(texels(64 + 36, 4, 64 + 39, 7), false) == 255);
    CHECK(at(texels(-30, 4, -26, 12), true) == 255);
    CHECK(at(texels(-26, 4, -23, 12), true) == 0);   // -24 wraps to 40
    CHECK(at(texels(0, 0, 70, 70), true) == 0);      // everything
    CoordinateBox unknown = texels(0, 0, 8, 8);
    unknown.known = false;
    CHECK(at(unknown) == 0);
}

TEST_CASE("region: a box across the edge of a repeated texture reads both sides") {
    std::vector<uint8_t> data(64 * 64 * 4, 255);
    data[3] = 0;   // texel (0, 0)
    AlphaGrid grid;
    REQUIRE(build_alpha_grid(grid, gpu::FORMAT_BGRA8, data.data(), 64, 64, 256));
    CHECK(region_min_alpha(grid, 64, 64, texels(56, 2, 66, 6), true, true) == 0);
    CHECK(region_min_alpha(grid, 64, 64, texels(56, 2, 60, 6), true, true) == 255);
}

TEST_CASE("region: coordinates that are not numbers give no box") {
    const float good[] = {0.25f, 0.5f, 0, 0, 0.75f, 0.125f, 0, 0};
    const CoordinateBox box = coordinate_box(good, 4, 2);
    CHECK(box.known);
    CHECK(box.u0 == 0.25f);
    CHECK(box.u1 == 0.75f);
    CHECK(box.v0 == 0.125f);
    CHECK(box.v1 == 0.5f);
    const float bad[] = {0.25f, 0.5f, NAN, 0};
    CHECK_FALSE(coordinate_box(bad, 2, 2).known);
    CHECK_FALSE(coordinate_box(good, 4, 0).known);
}

TEST_CASE("region: a fixed-function program's coordinates that are an attribute") {
    const std::string hlsl =
        "V2P main(VIn i) {\n\tfloat4 v9 = i.a9;\n\tfloat4 v10 = defaults[10];\n\t{\n\t\tfloat4 t = v9;\n\t\tt.w = 1;\n"
        "\t\to.t0 = t;\n\t}\n\t{\n\t\tfloat4 t = v10;\n\t\tt.w = 1;\n\t\to.t1 = t;\n\t}\n\t{\n\t\tfloat4 t = v9;\n"
        "\t\tt = mul(t, textureMatrix[2]);\n\t\tt.w = 1;\n\t\to.t2 = t;\n\t}\n}\n";
    CHECK(coordinate_attribute(hlsl, 0) == 9);
    CHECK(coordinate_attribute(hlsl, 1) == -1);   // a default, not an attribute
    CHECK(coordinate_attribute(hlsl, 2) == -1);   // transformed
    CHECK(coordinate_attribute(hlsl, 3) == -1);
}

TEST_CASE("region: a vertex program's coordinates that are an attribute") {
    const auto program = [](const std::string& block) {
        return "V2P main(VIn i) {\n\tfloat4 v4 = i.a4;\n" + block + "\to.t0 = oT0; o.t1 = oT1;\n}\n";
    };
    const std::string copy =
        "\t{\n\t\tfloat4 A = (r2.yyyy), B = (v4.xyzw), C = (v4.xyzw);\n\t\tfloat4 M = A;\n\t\tfloat4 L = C;\n"
        "\t\ta0 = (int)floor(A.x + 0.001);\n\t\toT0.xy = L.xy;\n\t}\n";
    CHECK(coordinate_attribute(program(copy), 0) == 4);
    CHECK(coordinate_attribute(program(copy), 1) == -1);
    // written twice, computed, swizzled, or with a w: not an attribute as it is
    CHECK(coordinate_attribute(program(copy + copy), 0) == -1);
    std::string swizzled = copy;
    swizzled.replace(swizzled.find("C = (v4.xyzw)"), 13, "C = (v4.yxzw)");
    CHECK(coordinate_attribute(program(swizzled), 0) == -1);
    std::string sum = copy;
    sum.replace(sum.find("float4 L = C;"), 13, "float4 L = A + C;");
    CHECK(coordinate_attribute(program(sum), 0) == -1);
    std::string w = copy;
    w.replace(w.find("oT0.xy = L.xy;"), 14, "oT0.xyzw = L.xyzw;");
    CHECK(coordinate_attribute(program(w), 0) == -1);
}

TEST_CASE("alpha: the units sampled at the interpolated coordinates themselves") {
    const std::string hlsl =
        "float4 main(V2P i) : SV_Target {\n\tfloat4 t0 = float4(1, 1, 1, 1);\n"
        "\tt0 = Fetch0((i.t0).xy * textureScale[0].xy);\n\tfloat4 t1 = float4(1, 1, 1, 1);\n"
        "\tt1 = Fetch1((i.t1).xy / (i.t1).w * textureScale[1].xy);\n\tfloat4 t2 = float4(1, 1, 1, 1);\n"
        "\tt2 = Fetch2((float4(i.t2.xy + offset2, 0, 1)).xy * textureScale[2].xy);\n\tfloat4 current = v0, temporary = 0;\n"
        "\t{\n\t\tfloat4 alpha = t0 * t1 * t2;\n\t\tcurrent = saturate(float4(colour.rgb, alpha.a));\n\t}\n"
        "\tfloat4 result = current;\n\t{\n\t\tif (!(a > r)) discard;\n\t}\n\treturn result;\n}\n";
    const AlphaFormula formula = alpha_formula(hlsl);
    REQUIRE(formula.known);
    CHECK(formula.plain == 0b0011);
}

TEST_CASE("region: a remembered answer is reused only while nothing it depends on has changed") {
    AlphaGrid grid = grid_with_one_hole();
    grid.serial = 7;
    const CoordinateBox near_hole = texels(36, 4, 39, 7);
    RegionMemo memo;
    const auto ask = [&](uint32_t slot, float scale, bool wrap) {
        return remembered_min_alpha(memo, grid, 64, 64, near_hole, slot, scale, scale, wrap, wrap);
    };
    CHECK(ask(1, 1.0f, false) == 0);
    grid.smallest[2][10] = 255;          // the same serial: the grid is not looked at again
    CHECK(ask(1, 1.0f, false) == 0);
    grid.serial = 8;                     // another texture, or a replaced content
    CHECK(ask(1, 1.0f, false) == 255);
    grid.smallest[2][10] = 0;
    CHECK(ask(1, 1.0f, false) == 255);
    CHECK(ask(2, 1.0f, false) == 0);     // another box of the geometry
    grid.smallest[2][10] = 255;
    CHECK(ask(2, 1.0f, false) == 0);
    CHECK(ask(2, 1.0f, true) == 255);    // another wrap
    grid.smallest[2][10] = 0;
    CHECK(ask(2, 1.0f, true) == 255);
    CHECK(ask(2, 1.0f + 1.0f / 1024.0f, true) == 0);   // another scale
    grid.serial = 0;                     // a grid without a number is never remembered
    CHECK(ask(2, 1.0f, true) == 0);
    grid.smallest[2][10] = 255;
    CHECK(ask(2, 1.0f, true) == 255);
}
