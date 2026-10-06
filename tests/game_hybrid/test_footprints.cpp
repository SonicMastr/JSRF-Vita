// The rows' A/B footprints (spec M9-D7): MMATRIX's and the math library's. Each names the memory outside the game
// globals that its function writes, computed from the stack and the call's registers before the original runs. A
// footprint that missed a write would let A/B apply it twice; integration_diff's hash comparison catches that in the
// game, these check each one.
#include <doctest/doctest.h>

#include <cstdint>
#include <initializer_list>
#include <string>

#include "../game/guest_memory.h"
#include "../game/matrix_fixture.h"
#include "footprints.h"
#include "game/hybrid/replacements.h"
#include "media/media.h"

using test_support::MatrixFixture;

namespace {

// The footprint of the row named `name` for a call with these registers and stack dwords.
game::Footprint footprint_of(const char* name, uint32_t ecx = 0, uint32_t edx = 0, const uint32_t* stack = nullptr,
                             uint32_t stack_count = 0) {
    const game::Replacement* row = game::find_replacement(name);
    REQUIRE_MESSAGE(row, name);
    REQUIRE_MESSAGE(row->footprint, name, " has no footprint");
    game::Footprint out;
    row->footprint(game::FootprintCall{ecx, edx, stack, stack_count}, out);
    return out;
}

// The same, for a call whose arguments are all on the stack (cdecl).
game::Footprint footprint_of_stack(const char* name, std::initializer_list<uint32_t> stack) {
    return footprint_of(name, 0, 0, stack.begin(), uint32_t(stack.size()));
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

TEST_CASE("math footprints: outputs through ECX, written only when the pointer is set") {
    MatrixFixture f;
    // spheres_touch's squared distance (a float) and closest_on_line's and distance_to_plane's closest point.
    check_region(footprint_of("math::spheres_touch", 0x0026E100), 0, 0x0026E100, 4);
    CHECK(footprint_of("math::spheres_touch", 0).count == 0);
    check_region(footprint_of("math::closest_on_line", 0x0026E100), 0, 0x0026E100, 12);
    CHECK(footprint_of("math::closest_on_line", 0).count == 0);
    check_region(footprint_of("math::distance_to_plane", 0x0026E100), 0, 0x0026E100, 12);
    CHECK(footprint_of("math::distance_to_plane", 0).count == 0);
    check_region(footprint_of("math::line_meets_plane", 0x0026E100), 0, 0x0026E100, 12);   // always written
    for (const char* name : {"math::between_ends", "math::inside_yz", "math::inside_zx", "math::inside_xy",
                             "math::point_in_triangle", "math::planes_facing", "math::restore_angle_table"})
        CHECK_MESSAGE(footprint_of(name, 0x0026E100, 0x0026E200).count == 0, name);
}

TEST_CASE("heap footprints: a returned uncommitted-range record and the heap's list head (spec M11 §4)") {
    MatrixFixture f;
    // A segment at 0x0026E000 whose heap is at 0x0026E400: the record (12 bytes) and Heap+0x4C.
    f.at<uint32_t>(0x0026E000 + 0x18) = 0x0026E400;
    const game::Footprint returned = footprint_of_stack("xapi::return_uncommitted_range", {0x0026E000, 0x0026E200});
    CHECK(returned.count == 2);
    check_region(returned, 0, 0x0026E200, 12);
    check_region(returned, 1, 0x0026E44C, 4);
}

TEST_CASE("math footprints: segments, rays and triangles at the first stack argument") {
    MatrixFixture f;
    // make_segment writes start, direction and end (0x2C bytes); make_ray stops after the direction (0x1C), and
    // leaves the end alone.
    check_region(footprint_of_stack("math::make_segment", {0x0026E100, 0x0026E200, 0x0026E300}), 0, 0x0026E100, 0x2C);
    check_region(footprint_of_stack("math::make_ray", {0x0026E100, 0x0026E200, 0x0026E300}), 0, 0x0026E100, 0x1C);
    // make_triangle writes p0, d and the normal (0x1C bytes); the version with vertices also stores the two corner
    // addresses at +0x20 and +0x24 (0x28 bytes, the unused dword at +0x1C included).
    check_region(footprint_of_stack("math::make_triangle", {0x0026E100, 0x0026E200, 0x0026E300, 0x0026E400}), 0,
                 0x0026E100, 0x1C);
    check_region(footprint_of_stack("math::make_triangle_with_vertices", {0x0026E100, 0x0026E200, 0x0026E300,
                                                                          0x0026E400}),
                 0, 0x0026E100, 0x28);
}

TEST_CASE("math footprints: closest_points' two optional outputs, the angles, and the look-at's two matrices") {
    MatrixFixture f;
    const game::Footprint both = footprint_of_stack("math::closest_points", {0x0026E100, 0x0026E200, 0x0026E300});
    CHECK(both.count == 2);
    check_region(both, 0, 0x0026E100, 12);
    check_region(both, 1, 0x0026E200, 12);
    const game::Footprint second = footprint_of_stack("math::closest_points", {0, 0x0026E200, 0x0026E300});
    CHECK(second.count == 1);
    check_region(second, 0, 0x0026E200, 12);
    CHECK(footprint_of_stack("math::closest_points", {0, 0, 0x0026E300}).count == 0);

    check_region(footprint_of_stack("matrix::matrix_angles", {0x0026E100, 0}), 0, 0x0026E100, 12);

    const game::Footprint look = footprint_of("matrix::look_at", 0x0026E100, 0x0026E200);
    CHECK(look.count == 2);
    check_region(look, 0, MatrixFixture::kFirst, 64);       // the current matrix
    check_region(look, 1, MatrixFixture::kRotation, 64);    // the rotation matrix 0x0022E600 points to
}

TEST_CASE("footprints: the templates for a method's object and an argument's (spec M12-D6)") {
    const uint32_t stack[2] = {0x00400000, 0x00500000};
    game::Footprint f;
    game::footprints::object_at_ecx<0x700C>(game::FootprintCall{0x001EFFB0, 0, nullptr, 0}, f);
    game::footprints::bytes_at_ecx<0x2978, 12>(game::FootprintCall{0x001EFFB0, 0, nullptr, 0}, f);
    game::footprints::object_at_argument<1, 0x20>(game::FootprintCall{0, 0, stack, 2}, f);
    game::footprints::bytes_at_argument<0, 0x10, 4>(game::FootprintCall{0, 0, stack, 2}, f);
    REQUIRE(f.count == 4);
    check_region(f, 0, 0x001EFFB0, 0x700C);
    check_region(f, 1, 0x001EFFB0 + 0x2978, 12);
    check_region(f, 2, 0x00500000, 0x20);
    check_region(f, 3, 0x00400010, 4);
    // A null object or argument, or an argument the call does not have, names nothing.
    game::Footprint none;
    game::footprints::object_at_ecx<8>(game::FootprintCall{0, 0, nullptr, 0}, none);
    const uint32_t null_argument[1] = {0};
    game::footprints::object_at_argument<0, 8>(game::FootprintCall{0, 0, null_argument, 1}, none);
    game::footprints::bytes_at_argument<1, 0, 8>(game::FootprintCall{0, 0, null_argument, 1}, none);
    CHECK(none.count == 0);
}

TEST_CASE("media footprints: each probe's inside flag and settings, and a relocated part table") {
    test_support::GuestMemory memory(0x00300000, 0x00310000);
    namespace media = game::media;
    constexpr uint32_t kList = 0x00300000;
    // Three probes, linked out of address order.
    const uint32_t probes[3] = {0x00300800, 0x00300100, 0x00300400};
    memory.at<media::ZoneList>(kList).probes = probes[0];
    memory.at<media::Probe>(probes[0]).next = probes[1];
    memory.at<media::Probe>(probes[1]).next = probes[2];
    memory.at<media::Probe>(probes[2]).next = 0;
    const game::Footprint three = footprint_of("media::update_probes", kList);
    CHECK(three.count == 3);
    for (uint32_t i = 0; i < 3; ++i) check_region(three, i, probes[i] + 0x0C, 0x38);
    CHECK(!three.overflowed);
    CHECK(footprint_of("media::update_probes", 0).count == 0);

    // Nine probes, more than a footprint's regions: one region from the lowest probe's to the end of the highest's.
    for (uint32_t i = 0; i < 9; ++i) {
        const uint32_t probe = 0x00302000 + 0x100 * (8 - i);
        if (i == 0) memory.at<media::ZoneList>(kList).probes = probe;
        else memory.at<media::Probe>(probe + 0x100).next = probe;
        memory.at<media::Probe>(probe).next = 0;
    }
    const game::Footprint nine = footprint_of("media::update_probes", kList);
    CHECK(nine.count == 1);
    check_region(nine, 0, 0x00302000 + 0x0C, 0x800 + 0x38);
    CHECK(!nine.overflowed);

    // A part table: the header's offset and the parts it names, as they are before the call relocates them.
    constexpr uint32_t kHeader = 0x00304000;
    memory.at<uint8_t>(kHeader + 1) = 3;
    memory.at<uint32_t>(kHeader + 4) = 0x40;
    const game::Footprint table = footprint_of_stack("media::relocate_parts", {kHeader});
    CHECK(table.count == 2);
    check_region(table, 0, kHeader + 4, 4);
    check_region(table, 1, kHeader + 0x40, 3 * 16);
    memory.at<uint8_t>(kHeader + 1) = 0;
    const game::Footprint empty = footprint_of_stack("media::relocate_parts", {kHeader});
    CHECK(empty.count == 1);
    check_region(empty, 0, kHeader + 4, 4);
}
