#include <cmath>
#include <string>
#include <utility>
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

namespace {
// The grid of a 64x64 texture whose first level is opaque.
AlphaGrid opaque_grid() {
    const std::vector<uint8_t> first(64 * 64 * 4, 255);
    AlphaGrid grid;
    REQUIRE(build_alpha_grid(grid, gpu::FORMAT_BGRA8, first.data(), 64, 64, 256));
    return grid;
}
// A BGRA8 level of `size` x `size` texels, opaque but for `alpha` at (x, y).
std::vector<uint8_t> level_with(uint32_t size, uint32_t x, uint32_t y, uint8_t alpha) {
    std::vector<uint8_t> level(size * size * 4, 255);
    level[(y * size + x) * 4 + 3] = alpha;
    return level;
}
// Whether exactly the cells of `rows` x `columns` (bits) hold `low`, and every other cell 255.
bool lowered(const AlphaGrid& grid, uint32_t rows, uint32_t columns, uint8_t low) {
    for (uint32_t row = 0; row < 16; ++row)
        for (uint32_t column = 0; column < 16; ++column)
            if (grid.smallest[row][column] != ((rows >> row & 1) && (columns >> column & 1) ? low : 255)) return false;
    return true;
}
}  // namespace

TEST_CASE("region: a further level's texel lowers the cells its samples can come from") {
    // level 2 of 64x64 is 16x16, a texel a cell. With the margin of region_min_alpha, texel 10 is read from
    // u in [(10 - 1.5) / 16, (10 + 2.5) / 16): cells 8 to 12; and row 2 from cells 0 to 4
    AlphaGrid grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(16, 10, 2, 0).data(), 16, 16, 64));
    CHECK(lowered(grid, 0x001F, 0x1F00, 0));
    // the box of a draw is asked of the first level's cells, as before
    CHECK(region_min_alpha(grid, 64, 64, texels(8, 30, 28, 60), false, false) == 255);
    CHECK(region_min_alpha(grid, 64, 64, texels(8, 2, 24, 30), false, false) == 255);    // left of cell 8
    CHECK(region_min_alpha(grid, 64, 64, texels(8, 2, 34, 30), false, false) == 0);
    CHECK(region_min_alpha(grid, 64, 64, texels(36, 26, 44, 60), false, false) == 255);  // below row 4

    // a sample at the edge of a repeated texture reads the other side's texel: (0, 15) lowers both sides
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(16, 0, 15, 0).data(), 16, 16, 64));
    CHECK(lowered(grid, 0xE003, 0xC007, 0));

    // a texel that is not 0 lowers to its value, and nothing is raised
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(16, 10, 2, 100).data(), 16, 16, 64));
    CHECK(lowered(grid, 0x001F, 0x1F00, 100));
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(32, 21, 5, 200).data(), 32, 32, 128));
    CHECK(grid.smallest[2][10] == 100);
    grid.smallest[2][10] = 0;
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(16, 10, 2, 100).data(), 16, 16, 64));
    CHECK(grid.smallest[2][10] == 0);

    // the small levels are read from everywhere
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(2, 1, 0, 0).data(), 2, 2, 8));
    CHECK(lowered(grid, 0xFFFF, 0xFFFF, 0));
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(1, 0, 0, 7).data(), 1, 1, 4));
    CHECK(lowered(grid, 0xFFFF, 0xFFFF, 7));
    CHECK_FALSE(fold_alpha_level(grid, gpu::FORMAT_BGRA8, level_with(1, 0, 0, 7).data(), 0, 1, 4));
    CHECK_FALSE(fold_alpha_level(grid, gpu::FORMAT_DEPTH, level_with(1, 0, 0, 7).data(), 1, 1, 4));
}

TEST_CASE("region: a further level in blocks is read texel by texel, without the padding of a small one") {
    // BC2, 16x16: four bits of alpha a texel, two rows of blocks of 64 bytes. Texel (10, 2) is in block (2, 0),
    // its nibble the low one of byte 2 * 2 + 10 % 4 / 2 = 5
    std::vector<uint8_t> level(4 * 4 * 16, 0xFF);
    level[2 * 16 + 5] = 0xF0;
    AlphaGrid grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BC2, level.data(), 16, 16, 64));
    CHECK(lowered(grid, 0x001F, 0x1F00, 0));   // as the BGRA8 level with the same hole, not the whole block's cells

    // BC2, 2x2 in one block: the twelve texels outside the level are padding, here of alpha 0
    std::vector<uint8_t> small(16, 0);
    small[0] = 0xFF;   // row 0: texels 0 and 1
    small[2] = 0xFF;   // row 1
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BC2, small.data(), 2, 2, 16));
    CHECK(lowered(grid, 0, 0, 0));
    small[2] = 0x0F;   // texel (1, 1) is 0
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BC2, small.data(), 2, 2, 16));
    CHECK(lowered(grid, 0xFFFF, 0xFFFF, 0));

    // BC1, 16x16: a block of three colours (colour0 <= colour1) whose texel (2, 1) has index 3, at block (2, 0)
    std::vector<uint8_t> one_bit(4 * 4 * 8, 0);
    for (size_t block = 0; block < 16; ++block) one_bit[block * 8] = 1;   // colour0 1 > colour1 0: four colours, opaque
    uint8_t* holed = one_bit.data() + 2 * 8;
    holed[0] = 0;
    holed[2] = 1;                 // colour0 0 <= colour1 1
    holed[4 + 1] = 3 << (2 * 2);  // row 1, texel 2
    grid = opaque_grid();
    REQUIRE(fold_alpha_level(grid, gpu::FORMAT_BC1, one_bit.data(), 16, 16, 32));
    CHECK(lowered(grid, 0x800F, 0x1F00, 0));   // texel (10, 1): its rows begin at (1 - 1.5) / 16, which is row 15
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
        return remembered_min_alpha(memo, grid, 64, 64, near_hole, slot, scale, scale, wrap, wrap, {}, CellOrder::kNone)
            .box;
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

namespace {
// A BGRA8 level of `width` x `height` texels, opaque but for the texel (x, y): its grid.
AlphaGrid grid_holed_at(uint32_t width, uint32_t height, uint32_t x, uint32_t y) {
    std::vector<uint8_t> data(static_cast<size_t>(width) * height * 4, 255);
    data[(static_cast<size_t>(y) * width + x) * 4 + 3] = 0;
    AlphaGrid grid;
    REQUIRE(build_alpha_grid(grid, gpu::FORMAT_BGRA8, data.data(), width, height, width * 4));
    return grid;
}
// The texture of most tests below: 256x256 with a hole in its middle, the texel (128, 128). Its cell is (8, 8), which
// is u and v from 0.5 to 0.5625.
AlphaGrid grid_holed_in_the_middle() { return grid_holed_at(256, 256, 128, 128); }

// Kept geometry of two float4s a vertex, as device.cpp keeps it: a position, then texture coordinates (u, v, 0, 1) in
// slot 1. The positions are a hundred units apart, as a world's are, so no cells can come of slot 0.
struct Mesh {
    std::vector<float> vertices;
    std::vector<uint32_t> indices;
    uint32_t count() const { return static_cast<uint32_t>(vertices.size() / 8); }
    uint32_t vertex(float u, float v) {
        const float at = 100.0f * static_cast<float>(count());
        vertices.insert(vertices.end(), {at, -at, 7, 1, u, v, 0, 1});
        return count() - 1;
    }
    Mesh& triangle(float u0, float v0, float u1, float v1, float u2, float v2) {
        for (const auto& [u, v] : {std::pair{u0, v0}, std::pair{u1, v1}, std::pair{u2, v2}})
            indices.push_back(vertex(u, v));
        return *this;
    }
    // Of the coordinates (slot 1).
    CoordinateBox box() const { return coordinate_box(vertices.data() + 4, 8, count()); }
};
// Two triangles, one on each side of the middle: their box holds it, they do not.
Mesh around_the_middle() {
    Mesh mesh;
    mesh.triangle(0.1f, 0.1f, 0.2f, 0.1f, 0.1f, 0.2f).triangle(0.8f, 0.8f, 0.9f, 0.8f, 0.8f, 0.9f);
    return mesh;
}

std::vector<TriangleCells> cells_of_mesh(const Mesh& mesh) {
    const CoordinateBox boxes[2] = {coordinate_box(mesh.vertices.data(), 8, mesh.count()), mesh.box()};
    return triangle_cells(mesh.vertices.data(), 8, 2, mesh.count(), mesh.indices.data(),
                          static_cast<uint32_t>(mesh.indices.size()), boxes);
}
// The two bounds of the mesh's coordinates on a `size` x `size` texture, `wrap` on both axes.
RegionBounds bounds_of(const Mesh& mesh, const AlphaGrid& grid, uint32_t size, bool wrap,
                       CellOrder order = CellOrder::kList, float scale = 1) {
    RegionMemo memo;
    return remembered_min_alpha(memo, grid, size, size, mesh.box(), 1, scale, scale, wrap, wrap, cells_of_mesh(mesh),
                                order);
}
}  // namespace

TEST_CASE("region: triangles on both sides of a hole do not read it, though their box holds it") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    const Mesh mesh = around_the_middle();
    for (const bool wrap : {false, true}) {
        const RegionBounds bounds = bounds_of(mesh, grid, 256, wrap);
        CHECK(bounds.box == 0);
        CHECK(bounds.triangles == 255);
    }
    // cells are kept for the coordinates only, once for the indices as a list and once as a strip
    const std::vector<TriangleCells> cells = cells_of_mesh(mesh);
    REQUIRE(cells.size() == 2);
    CHECK(cells[0].slot == 1);
    CHECK(cells[0].order == CellOrder::kList);
    CHECK(cells[1].slot == 1);
    CHECK(cells[1].order == CellOrder::kStrip);
    CHECK(cells.size() * sizeof(TriangleCells) <= 200);   // bytes a geometry, in the usual case
}

TEST_CASE("region: a triangle within the margin of a hole's cell reads it") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    const float texel = 1.0f / 256;
    // A triangle that stops short of the hole's cell (u from 0.5) by `gap` texels, with one beyond it so that the box
    // holds the cell either way
    const auto left_of = [&](float gap) {
        Mesh mesh;
        mesh.triangle(0.1f, 0.52f, 0.5f - gap * texel, 0.52f, 0.1f, 0.55f)
            .triangle(0.8f, 0.52f, 0.9f, 0.52f, 0.8f, 0.55f);
        return bounds_of(mesh, grid, 256, false);
    };
    CHECK(left_of(2).box == 0);
    CHECK(left_of(2).triangles == 0);       // two texels short: within the margin of 2.5
    CHECK(left_of(3).triangles == 255);     // three: past it
    // the same on the other side, where the cell ends at 0.5625, and above it in v
    const auto right_of = [&](float gap) {
        Mesh mesh;
        mesh.triangle(0.5625f + gap * texel, 0.52f, 0.7f, 0.52f, 0.5625f + gap * texel, 0.55f)
            .triangle(0.1f, 0.52f, 0.2f, 0.52f, 0.1f, 0.55f);
        return bounds_of(mesh, grid, 256, false);
    };
    CHECK(right_of(2).triangles == 0);
    CHECK(right_of(3).triangles == 255);
    const auto above = [&](float gap) {
        Mesh mesh;
        mesh.triangle(0.52f, 0.1f, 0.55f, 0.1f, 0.52f, 0.5f - gap * texel)
            .triangle(0.52f, 0.8f, 0.55f, 0.8f, 0.52f, 0.9f);
        return bounds_of(mesh, grid, 256, false);
    };
    CHECK(above(2).triangles == 0);
    CHECK(above(3).triangles == 255);
}

TEST_CASE("region: a triangle that spans a period reads every cell of that axis") {
    // a hole in the middle column, near the top: (128, 40) is cell column 8, row 2
    const AlphaGrid grid = grid_holed_at(256, 256, 128, 40);
    // a triangle of rows 1 to 3 from u = 0.6 to `u1`, and one of rows 7 to 9 that puts the box over column 8
    const auto reaching = [&](float u1) {
        Mesh mesh;
        mesh.triangle(0.6f, 0.1f, u1, 0.1f, 0.6f, 0.2f).triangle(0.5f, 0.5f, 0.55f, 0.5f, 0.5f, 0.6f);
        return bounds_of(mesh, grid, 256, true);
    };
    CHECK(reaching(1.45f).box == 0);
    CHECK(reaching(1.45f).triangles == 255);   // 15 of the 16 columns, not the hole's
    CHECK(reaching(1.55f).triangles == 0);     // a whole period: every column
}

TEST_CASE("region: coordinates past 1 repeat on a wrapped axis and send a clamped one back to the box") {
    // column 0: a clamped coordinate below 0 reads it, a repeated one reads the column of its fraction
    const AlphaGrid left = grid_holed_at(256, 256, 4, 128);
    Mesh below;
    below.triangle(-0.6f, 0.5f, -0.5f, 0.5f, -0.6f, 0.55f).triangle(0.8f, 0.5f, 0.9f, 0.5f, 0.8f, 0.55f);
    CHECK(bounds_of(below, left, 256, true).box == 0);
    CHECK(bounds_of(below, left, 256, true).triangles == 255);
    CHECK(bounds_of(below, left, 256, false).box == 0);
    CHECK(bounds_of(below, left, 256, false).triangles == 0);
    // column 15, past 1: the same
    const AlphaGrid right = grid_holed_at(256, 256, 250, 128);
    Mesh above;
    above.triangle(0.1f, 0.5f, 0.2f, 0.5f, 0.1f, 0.55f).triangle(1.5f, 0.5f, 1.6f, 0.5f, 1.5f, 0.55f);
    CHECK(bounds_of(above, right, 256, true).triangles == 255);
    CHECK(bounds_of(above, right, 256, false).triangles == 0);
    // rows, with coordinates below 0 in v
    const AlphaGrid top = grid_holed_at(256, 256, 128, 4);
    Mesh over;
    over.triangle(0.5f, -0.6f, 0.5f, -0.5f, 0.55f, -0.6f).triangle(0.5f, 0.8f, 0.5f, 0.9f, 0.55f, 0.8f);
    CHECK(bounds_of(over, top, 256, true).triangles == 255);
    CHECK(bounds_of(over, top, 256, false).triangles == 0);
    // coordinates within [0, 1], ends included, keep the cells on a clamped axis
    Mesh whole;
    whole.triangle(0.0f, 0.5f, 0.1f, 0.5f, 0.0f, 0.55f).triangle(0.9f, 0.5f, 1.0f, 0.5f, 0.9f, 0.55f);
    const AlphaGrid middle = grid_holed_in_the_middle();
    CHECK(bounds_of(whole, middle, 256, false).box == 0);
    CHECK(bounds_of(whole, middle, 256, false).triangles == 255);
}

TEST_CASE("region: the triangles' cells are not for a texture smaller than their margin") {
    const Mesh mesh = around_the_middle();
    RegionMemo memo;
    const auto ask = [&](uint32_t width, uint32_t height) {
        const AlphaGrid grid = grid_holed_at(width, height, width / 2, height / 2);
        memo = {};
        return remembered_min_alpha(memo, grid, width, height, mesh.box(), 1, 1, 1, false, false, cells_of_mesh(mesh),
                                    CellOrder::kList);
    };
    CHECK(ask(128, 256).triangles == 0);
    CHECK(ask(256, 128).triangles == 0);
    CHECK(ask(256, 256).triangles == 255);
    CHECK(ask(512, 512).triangles == 255);
    CHECK(ask(512, 256).triangles == 255);
}

TEST_CASE("region: the triangles' cells are of the coordinates as they are: a scale leaves the box proof") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    const Mesh mesh = around_the_middle();
    CHECK(bounds_of(mesh, grid, 256, false).triangles == 255);
    const RegionBounds larger = bounds_of(mesh, grid, 256, false, CellOrder::kList, 1.001f);
    CHECK(larger.box == 0);
    CHECK(larger.triangles == 0);
    // half the size misses the hole even by its box
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kList, 0.5f).box == 255);
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kList, 0.5f).triangles == 255);
    // a scale on one axis alone
    for (const auto& [u, v] : {std::pair{1.001f, 1.0f}, std::pair{1.0f, 1.001f}}) {
        RegionMemo memo;
        CHECK(remembered_min_alpha(memo, grid, 256, 256, mesh.box(), 1, u, v, false, false, cells_of_mesh(mesh),
                                   CellOrder::kList)
                  .triangles == 0);
    }
}

TEST_CASE("region: a slot with a coordinate that is no number, or far from the texture, has no cells") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    Mesh nan = around_the_middle();
    nan.vertices[8 * 2 + 4] = NAN;
    CHECK(cells_of_mesh(nan).empty());
    CHECK(bounds_of(nan, grid, 256, false).box == 0);
    CHECK(bounds_of(nan, grid, 256, false).triangles == 0);
    // beyond the coordinates the cells are built for
    Mesh far = around_the_middle();
    far.vertex(5000.0f, 0.15f);
    CHECK(far.box().known);
    CHECK(cells_of_mesh(far).empty());
    // an index that names no vertex
    Mesh broken = around_the_middle();
    broken.indices[4] = 6;
    CHECK(cells_of_mesh(broken).empty());
}

TEST_CASE("region: a strip's triangles are every three indices in a row") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    const Mesh mesh = around_the_middle();   // as a strip it has a triangle from (0.2, 0.1) to (0.8, 0.8)
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kList).triangles == 255);
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kStrip).triangles == 0);
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kNone).triangles == 0);   // lines, points: the box
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kNone).box == 0);
}

TEST_CASE("region: a triangle that names a vertex twice draws nothing and reads nothing") {
    const AlphaGrid grid = grid_holed_in_the_middle();
    Mesh mesh = around_the_middle();
    mesh.indices = {0, 1, 2, 2, 3, 3, 4, 5};   // one strip: the two triangles joined by triangles of no area
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kStrip).box == 0);
    CHECK(bounds_of(mesh, grid, 256, false, CellOrder::kStrip).triangles == 255);
}

TEST_CASE("region: cells that say no more than the box are not kept") {
    Mesh one;
    one.triangle(0.1f, 0.1f, 0.9f, 0.1f, 0.1f, 0.9f);
    CHECK(cells_of_mesh(one).empty());
    // a grid of quads over the whole texture: its triangles read what its box reads
    Mesh sheet;
    for (uint32_t y = 0; y < 4; ++y)
        for (uint32_t x = 0; x < 4; ++x) {
            const float u = x / 4.0f, v = y / 4.0f, w = 0.25f;
            sheet.triangle(u, v, u + w, v, u, v + w).triangle(u + w, v, u + w, v + w, u, v + w);
        }
    CHECK(cells_of_mesh(sheet).empty());
    Mesh no_triangles;
    no_triangles.vertex(0.1f, 0.1f);
    CHECK(cells_of_mesh(no_triangles).empty());
}

TEST_CASE("region: of a vertex's float4s only those whose cells say more than their box are kept") {
    // as a stage's geometry: a world position, one normal, one colour, and coordinates that miss the middle
    const float uv[6][2] = {{0.1f, 0.1f}, {0.2f, 0.1f}, {0.1f, 0.2f}, {0.8f, 0.8f}, {0.9f, 0.8f}, {0.8f, 0.9f}};
    std::vector<float> vertices;
    for (int i = 0; i < 6; ++i) {
        const float x = 100.0f * static_cast<float>(i);
        vertices.insert(vertices.end(), {x, -x, 250, 1, 0, 0, 1, 1, 1, 0.5f, 0.25f, 1, uv[i][0], uv[i][1], 0, 1});
    }
    CoordinateBox boxes[4];
    for (uint32_t slot = 0; slot < 4; ++slot) boxes[slot] = coordinate_box(vertices.data() + 4 * slot, 16, 6);
    const uint32_t indices[] = {0, 1, 2, 3, 4, 5};
    const std::vector<TriangleCells> cells = triangle_cells(vertices.data(), 16, 4, 6, indices, 6, boxes);
    REQUIRE(cells.size() == 2);
    CHECK(cells[0].slot == 3);
    CHECK(cells[1].slot == 3);
    CHECK(cells.size() * sizeof(TriangleCells) <= 200);
}

// The cells are built for a slot that looks like a coordinate of two floats (the fetch makes its z 0 and its w 1) near
// the texture, and for no other: a filter for cost, since the walk over the triangles is paid once a geometry.
TEST_CASE("region: only a slot that looks like a coordinate of two floats has cells") {
    // the coordinates' slot (slot 1) of a mesh that misses the hole, with one of its four components changed
    const auto with = [](int component, float value) {
        Mesh mesh = around_the_middle();
        for (uint32_t i = 0; i < mesh.count(); ++i) mesh.vertices[8 * i + 4 + component] = value;
        return mesh;
    };
    CHECK(cells_of_mesh(with(2, 1.0f)).empty());   // as a normal: z is not 0
    CHECK(cells_of_mesh(with(3, 0.5f)).empty());   // as a colour: w is not 1
    Mesh one_vertex = around_the_middle();
    one_vertex.vertices[8 * 4 + 6] = 0.25f;        // one vertex's z is enough
    CHECK(cells_of_mesh(one_vertex).empty());

    // far from the texture, though a repeated texture would read the same cells
    const auto moved = [](float u, float v) {
        Mesh mesh = around_the_middle();
        for (uint32_t i = 0; i < mesh.count(); ++i) {
            mesh.vertices[8 * i + 4] += u;
            mesh.vertices[8 * i + 5] += v;
        }
        return mesh;
    };
    CHECK(cells_of_mesh(moved(9, 0)).empty());
    CHECK(cells_of_mesh(moved(-9, 0)).empty());
    CHECK(cells_of_mesh(moved(0, 9)).empty());
    CHECK(cells_of_mesh(moved(0, -9)).empty());
    // within [-8, 8] they are built
    CHECK(cells_of_mesh(moved(7, -7)).size() == 2);
}

TEST_CASE("region: a remembered answer is the order's too") {
    AlphaGrid grid = grid_holed_in_the_middle();
    grid.serial = 3;
    const Mesh mesh = around_the_middle();
    const std::vector<TriangleCells> cells = cells_of_mesh(mesh);
    RegionMemo memo;
    const auto ask = [&](CellOrder order) {
        return remembered_min_alpha(memo, grid, 256, 256, mesh.box(), 1, 1, 1, false, false, cells, order).triangles;
    };
    CHECK(ask(CellOrder::kList) == 255);
    CHECK(ask(CellOrder::kStrip) == 0);
    CHECK(ask(CellOrder::kNone) == 0);
    CHECK(ask(CellOrder::kList) == 255);
    CHECK(ask(CellOrder::kStrip) == 0);
    grid.smallest[8][8] = 255;   // remembered: the grid is not looked at again
    CHECK(ask(CellOrder::kStrip) == 0);
}
