// The MMATRIX rows' A/B footprints (spec M9-D7): each names the memory outside the game globals that its function
// writes, computed from the stack and the call's registers before the original runs. A footprint that missed a write
// would let A/B apply it twice; integration_diff's hash comparison catches that in the game, these check each one.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>

#include "../game/matrix_fixture.h"
#include "game/hybrid/replacements.h"

using test_support::MatrixFixture;

namespace {

// The footprint of the row named `name` for a call with these registers and stack dwords.
game::Footprint footprint_of(const char* name, uint32_t ecx = 0, uint32_t edx = 0) {
    const game::Replacement* row = game::find_replacement(name);
    REQUIRE_MESSAGE(row, name);
    REQUIRE_MESSAGE(row->footprint, name, " has no footprint");
    game::Footprint out;
    row->footprint(game::FootprintCall{ecx, edx, nullptr, 0}, out);
    return out;
}

void check_region(const game::Footprint& f, uint32_t index, uint32_t address, uint32_t size) {
    REQUIRE(f.count > index);
    CHECK(f.regions[index].address == address);
    CHECK(f.regions[index].size == size);
}

}  // namespace

TEST_CASE("matrix footprints: the current matrix, or the next slot and the cell for a push") {
    MatrixFixture f;
    const game::Footprint load = footprint_of("matrix::load", MatrixFixture::kSpare);
    CHECK(load.count == 1);
    check_region(load, 0, MatrixFixture::kFirst, 64);   // the current matrix, not the source at ECX

    const game::Footprint push = footprint_of("matrix::push");
    CHECK(push.count == 2);
    check_region(push, 0, MatrixFixture::kFirst + 64, 64);   // the slot the push fills
    check_region(push, 1, MatrixFixture::kCell, 4);          // and the cell it moves

    const game::Footprint pop = footprint_of("matrix::pop");
    CHECK(pop.count == 1);
    check_region(pop, 0, MatrixFixture::kCell, 4);
}

TEST_CASE("matrix footprints: outputs through ECX, the scratch matrix, and a point batch") {
    MatrixFixture f;
    check_region(footprint_of("matrix::store", 0x0026E100), 0, 0x0026E100, 64);
    check_region(footprint_of("matrix::get_translation", 0x0026E100), 0, 0x0026E100, 12);
    check_region(footprint_of("matrix::transform_point", 0x0026E100, 0x0026E200), 0, 0x0026E100, 12);

    const game::Footprint axis = footprint_of("matrix::rotate_axis", MatrixFixture::kSpare);
    CHECK(axis.count == 2);
    check_region(axis, 0, MatrixFixture::kFirst, 64);
    check_region(axis, 1, MatrixFixture::kBlock, 64);   // the scratch matrix

    // Three points 48 bytes apart: from the first output to the end of the third (two strides and one Float4).
    const game::matrix::PointBatch batch = {0x0026E400, 0x0026E000, 48, 12};
    f.write(MatrixFixture::kSpare + 0x300, &batch, sizeof batch);
    const game::Footprint points = footprint_of("matrix::transform_points", MatrixFixture::kSpare + 0x300, 3);
    CHECK(points.count == 1);
    check_region(points, 0, 0x0026E400, 2 * 48 + 16);
    CHECK(footprint_of("matrix::transform_points", MatrixFixture::kSpare + 0x300, 0).count == 0);

    CHECK(footprint_of("matrix::restore_stack").count == 0);   // it writes only globals
}
