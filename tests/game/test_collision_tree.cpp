// The collision tree's walk (0x0001D940, 0x0001D7B0), its point-set move (0x0001B3A0) and the three box helpers
// (0x00017CC0, 0x00017A50, 0x00017BC0), on guest memory with the matrix stack of matrix_fixture.h.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <initializer_list>
#include <limits>

#include "collision/collision.h"
#include "matrix_fixture.h"

using test_support::MatrixFixture;
namespace c = game::collision;
using game::Vector3;

namespace {

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}

void check_point(const Vector3& v, float x, float y, float z) {
    CHECK(bits(v.x) == bits(x));
    CHECK(bits(v.y) == bits(y));
    CHECK(bits(v.z) == bits(z));
}

void check_box(const c::Box& box, Vector3 min, Vector3 max) {
    check_point(box.min, min.x, min.y, min.z);
    check_point(box.max, max.x, max.y, max.z);
}

constexpr uint32_t kFill = 0xAAAAAAAAu;

// Guest memory for the box helpers: a box at kBox and points from kPoints.
struct BoxFixture : test_support::GuestMemory {
    static constexpr xmem::GuestAddr kBox = 0x00300000, kPoints = 0x00300100;
    BoxFixture() : GuestMemory(0x00300000, 0x00301000) { std::memset(&at<uint8_t>(kBox), 0xAA, kPoints - kBox); }
    c::Box* box() { return &at<c::Box>(kBox); }
    Vector3* points() { return &at<Vector3>(kPoints); }
    bool box_untouched() {
        for (uint32_t i = 0; i < sizeof(c::Box); i += 4)
            if (dword(kBox + i) != kFill) return false;
        return true;
    }
};

}  // namespace

TEST_CASE("collision tree: box_of_points leaves the box alone for a null box, null points or no points") {
    BoxFixture f;
    f.points()[0] = {1.0f, 2.0f, 3.0f};
    c::box_of_points(f.box(), f.points(), 0);   // 0x00017CDD: TEST ECX,ECX; JBE
    CHECK(f.box_untouched());
    c::box_of_points(f.box(), nullptr, 1);      // 0x00017CD1
    CHECK(f.box_untouched());
    c::box_of_points(nullptr, f.points(), 1);   // 0x00017CC5: nothing to write
    CHECK(f.box_untouched());
}

TEST_CASE("collision tree: box_of_points of one point copies its bits into both corners") {
    BoxFixture f;
    // A signalling NaN and a negative zero: the original copies the point with integer moves (0x00017CED-0x00017D13),
    // so both survive bit for bit.
    // The test writes the NaN's bits itself: a float that went through MSVC x86's x87 return would come back quiet.
    const uint32_t point[3] = {0x7F800001u, 0x80000000u, 0x40200000u};
    f.write(BoxFixture::kPoints, point, sizeof point);
    c::box_of_points(f.box(), f.points(), 1);
    CHECK(f.dword(BoxFixture::kBox) == 0x7F800001u);
    CHECK(f.dword(BoxFixture::kBox + 4) == 0x80000000u);
    CHECK(f.dword(BoxFixture::kBox + 0x0C) == 0x7F800001u);
    CHECK(f.dword(BoxFixture::kBox + 0x10) == 0x80000000u);
    CHECK(f.dword(BoxFixture::kBox + 0x08) == 0x40200000u);   // 2.5
    CHECK(f.dword(BoxFixture::kBox + 0x14) == 0x40200000u);
}

TEST_CASE("collision tree: box_of_points grows the box by min_float and max_float in their operand order") {
    BoxFixture f;
    Vector3* p = f.points();
    // Ties of signed zeros show the operand order: min_float(box, point) keeps the box's value on a tie, and
    // max_float(box, point) takes the point's (game/src/math/scalar.cpp: FCOM, then FCMOVE / FCMOVNE).
    p[0] = {0.0f, -0.0f, 1.0f};
    p[1] = {-0.0f, 0.0f, 1.0f};
    c::box_of_points(f.box(), p, 2);
    check_box(*f.box(), {0.0f, -0.0f, 1.0f}, {-0.0f, 0.0f, 1.0f});

    // A NaN in a point: min_float returns the point's NaN, max_float keeps the box's value; the next point then
    // replaces the NaN in the smaller corner, since nothing compares greater or equal to it.
    const float nan = std::numeric_limits<float>::quiet_NaN();
    p[0] = {1.0f, 2.0f, 3.0f};
    p[1] = {nan, 5.0f, -1.0f};
    p[2] = {0.5f, -2.0f, 4.0f};
    c::box_of_points(f.box(), p, 2);
    CHECK(std::isnan(f.box()->min.x));
    check_point(f.box()->max, 1.0f, 5.0f, 3.0f);
    CHECK(f.box()->min.y == 2.0f);
    CHECK(f.box()->min.z == -1.0f);
    c::box_of_points(f.box(), p, 3);
    check_box(*f.box(), {0.5f, -2.0f, -1.0f}, {1.0f, 5.0f, 4.0f});

    // A signalling NaN in a later point reaches the smaller corner through min_float's FLD and the FSTP at 0x00017D2C,
    // which leave it quieted (bit 22 set); the larger corner keeps the box's value. The test writes the bits itself.
    const uint32_t snan_points[6] = {0x3F800000u, 0x40000000u, 0x40400000u, 0x7F800001u, 0x40A00000u, 0xBF800000u};
    f.write(BoxFixture::kPoints, snan_points, sizeof snan_points);
    c::box_of_points(f.box(), f.points(), 2);
    CHECK(f.dword(BoxFixture::kBox) == 0x7FC00001u);          // min.x
    CHECK(f.dword(BoxFixture::kBox + 0x0C) == 0x3F800000u);   // max.x: 1
}

TEST_CASE("collision tree: box_of_points of 33 points") {
    BoxFixture f;
    Vector3* p = f.points();
    // x runs from -16 to 16; y = (7i mod 33) - 10 takes every value from -10 to 22 (7 is prime to 33); z = -(i mod 5).
    for (int i = 0; i < 33; ++i) p[i] = {float(i - 16), float((i * 7) % 33 - 10), -float(i % 5)};
    c::box_of_points(f.box(), p, 33);
    check_box(*f.box(), {-16.0f, -10.0f, -4.0f}, {16.0f, 22.0f, -0.0f});
    // i = 0 gives z = -0, and +0 never occurs: the larger corner's z is that negative zero.
    CHECK(f.dword(BoxFixture::kBox + 0x14) == 0x80000000u);
    CHECK(f.dword(BoxFixture::kBox + sizeof(c::Box)) == kFill);   // nothing past the box
}

TEST_CASE("collision tree: the boxes of two and three points") {
    BoxFixture f;
    Vector3* p = f.points();
    p[0] = {0.0f, 5.0f, -3.0f};
    p[1] = {-0.0f, -1.0f, -3.0f};
    p[2] = {7.0f, 2.0f, -8.0f};
    c::box_of_two_points(f.box(), &p[0], &p[1]);
    check_box(*f.box(), {0.0f, -1.0f, -3.0f}, {-0.0f, 5.0f, -3.0f});
    std::memset(f.box(), 0xAA, sizeof(c::Box));
    c::box_of_three_points(f.box(), &p[0], &p[1], &p[2]);
    check_box(*f.box(), {0.0f, -1.0f, -8.0f}, {7.0f, 5.0f, -3.0f});
    // The second point's negative zero took the larger corner's x on the tie; the third point's 7 then replaced it.
    // In another order the same three points give the same box.
    c::box_of_three_points(f.box(), &p[2], &p[0], &p[1]);
    check_box(*f.box(), {0.0f, -1.0f, -8.0f}, {7.0f, 5.0f, -3.0f});
    CHECK(f.dword(BoxFixture::kBox + sizeof(c::Box)) == kFill);
}

namespace {

// Point sets, nodes and buffers in the matrix fixture's spare room (0x0026E000-0x00270000).
struct TreeFixture : MatrixFixture {
    static constexpr xmem::GuestAddr kSets = kSpare;              // 0x40 bytes each
    static constexpr xmem::GuestAddr kNodes = kSpare + 0x400;     // 0x30 bytes each
    static constexpr xmem::GuestAddr kData = kSpare + 0x800;      // 0x100 bytes for each set: source, buffer 0, buffer 1

    TreeFixture() {
        set_angle(0, 0.0f, 1.0f);   // a binary angle of 0: sin 0, cos 1, so the rotations leave the matrix as it is
        std::memset(&at<uint8_t>(kSpare), 0xAA, 0x1800);
    }
    xmem::GuestAddr set_address(int i) { return kSets + 0x40 * uint32_t(i); }
    xmem::GuestAddr source_address(int i) { return kData + 0x100 * uint32_t(i); }
    xmem::GuestAddr buffer_address(int i, int b) { return source_address(i) + 0x40 + 0x40 * uint32_t(b); }
    c::PointSet& set(int i) { return at<c::PointSet>(set_address(i)); }
    // Set i with `count` source points, buffer index `index`.
    c::PointSet& make_set(int i, uint32_t index, std::initializer_list<Vector3> points) {
        c::PointSet& s = set(i);
        s.buffer_index = index;
        s.source = xmem::GuestPtr<Vector3>::at(source_address(i));
        s.buffers[0] = xmem::GuestPtr<Vector3>::at(buffer_address(i, 0));
        s.buffers[1] = xmem::GuestPtr<Vector3>::at(buffer_address(i, 1));
        s.count = uint32_t(points.size());
        uint32_t k = 0;
        for (const Vector3& v : points) at<Vector3>(source_address(i) + 12 * k++) = v;
        return s;
    }
    xmem::GuestAddr node_address(int i) { return kNodes + 0x30 * uint32_t(i); }
    c::TreeNode& node(int i) { return at<c::TreeNode>(node_address(i)); }
    // Node i translated by `t`, scale (s, s, s), angles 0, with point set `set` (-1: none) and no links yet.
    c::TreeNode& make_node(int i, Vector3 t, float s, int set_index) {
        c::TreeNode& n = node(i);
        n.translation = t;
        n.angles[0] = n.angles[1] = n.angles[2] = 0;
        n.scale = {s, s, s};
        n.points = set_index < 0 ? xmem::GuestPtr<c::PointSet>() : xmem::GuestPtr<c::PointSet>::at(set_address(set_index));
        n.first_child = xmem::GuestPtr<c::TreeNode>();
        n.next_sibling = xmem::GuestPtr<c::TreeNode>();
        return n;
    }
    void link_child(int parent, int child) { node(parent).first_child = xmem::GuestPtr<c::TreeNode>::at(node_address(child)); }
    void link_sibling(int a, int b) { node(a).next_sibling = xmem::GuestPtr<c::TreeNode>::at(node_address(b)); }
};

}  // namespace

TEST_CASE("collision tree: move_point_set flips the buffer and moves the points by the current matrix into it") {
    TreeFixture f;
    f.current() = {{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {10, 20, 30, 1}}};
    c::PointSet& s = f.make_set(0, 0, {{1.0f, 1.0f, 1.0f}, {-1.0f, 2.0f, 0.5f}});
    c::move_point_set(&s);
    CHECK(s.buffer_index == 1u);   // (0 - 1) & 1
    check_point(f.at<Vector3>(f.buffer_address(0, 1)), 12.0f, 23.0f, 34.0f);
    check_point(f.at<Vector3>(f.buffer_address(0, 1) + 12), 8.0f, 26.0f, 32.0f);
    CHECK(f.dword(f.buffer_address(0, 0)) == kFill);   // the other buffer is not written
    check_box(s.box, {8.0f, 23.0f, 32.0f}, {12.0f, 26.0f, 34.0f});

    // The next move writes buffer 0 and bounds that.
    f.current().m[3][0] = 100.0f;
    c::move_point_set(&s);
    CHECK(s.buffer_index == 0u);
    check_point(f.at<Vector3>(f.buffer_address(0, 0)), 102.0f, 23.0f, 34.0f);
    check_box(s.box, {98.0f, 23.0f, 32.0f}, {102.0f, 26.0f, 34.0f});

    // Only bit 0 survives: an index of 6 becomes (6 - 1) & 1 = 1.
    s.buffer_index = 6;
    c::move_point_set(&s);
    CHECK(s.buffer_index == 1u);
}

TEST_CASE("collision tree: move_point_set of no points flips the index only; a null set is nothing") {
    TreeFixture f;
    c::PointSet& s = f.make_set(0, 1, {});
    c::move_point_set(&s);
    CHECK(s.buffer_index == 0u);
    CHECK(f.dword(f.set_address(0)) == kFill);   // box_of_points of 0 points leaves the box alone
    CHECK(f.dword(f.buffer_address(0, 0)) == kFill);
    c::move_point_set(nullptr);
}

TEST_CASE("collision tree: a null source gives the matrix's translation for its first point (0x001BAB20's null test)") {
    TreeFixture f;
    f.current() = {{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {10, 20, 30, 1}}};
    c::PointSet& s = f.make_set(0, 0, {{5.0f, 5.0f, 5.0f}});
    s.source = xmem::GuestPtr<Vector3>();   // source + 12 * 0 is 0: transform_point copies row 3
    c::move_point_set(&s);
    check_point(f.at<Vector3>(f.buffer_address(0, 1)), 10.0f, 20.0f, 30.0f);
    check_box(s.box, {10.0f, 20.0f, 30.0f}, {10.0f, 20.0f, 30.0f});
}

TEST_CASE("collision tree: move_tree walks children before the next sibling and leaves the stack as it found it") {
    TreeFixture f;
    f.current() = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0.5f, 0, 0, 1}}};
    const game::matrix::Matrix before = f.current();
    const uint32_t cell_before = f.at<uint32_t>(MatrixFixture::kCell);
    // root (0) -> child 1 (scale 2) -> grandchild 3; child 1's sibling 2; root's sibling 4. The grandchild and the
    // root's sibling share point set 3, so the box it ends with tells which of them the walk visited last.
    f.make_set(0, 0, {{0.0f, 0.0f, 0.0f}});
    f.make_set(1, 0, {{1.0f, 1.0f, 1.0f}});
    f.make_set(2, 0, {{0.0f, 0.0f, 0.0f}});
    f.make_set(3, 0, {{0.0f, 0.0f, 0.0f}});
    f.make_node(0, {100.0f, 0.0f, 0.0f}, 1.0f, 0);
    f.make_node(1, {10.0f, 0.0f, 0.0f}, 2.0f, 1);
    f.make_node(2, {20.0f, 0.0f, 0.0f}, 1.0f, 2);
    f.make_node(3, {1.0f, 0.0f, 0.0f}, 1.0f, 3);
    f.make_node(4, {1000.0f, 0.0f, 0.0f}, 1.0f, 3);
    f.make_node(5, {7.0f, 7.0f, 7.0f}, 1.0f, -1);   // a node with no point set, under node 2
    f.link_child(0, 1);
    f.link_sibling(1, 2);
    f.link_child(1, 3);
    f.link_child(2, 5);
    f.link_sibling(0, 4);
    c::move_tree(&f.node(0));

    check_box(f.set(0).box, {100.5f, 0.0f, 0.0f}, {100.5f, 0.0f, 0.0f});
    check_box(f.set(1).box, {112.5f, 2.0f, 2.0f}, {112.5f, 2.0f, 2.0f});   // its own scale applies to its points
    check_box(f.set(2).box, {120.5f, 0.0f, 0.0f}, {120.5f, 0.0f, 0.0f});
    // Set 3 was moved twice: by the grandchild (110.5 + 2 * 1, into buffer 1), then by the root's sibling (into
    // buffer 0): children come before the next sibling.
    CHECK(f.set(3).buffer_index == 0u);
    check_point(f.at<Vector3>(f.buffer_address(3, 1)), 112.5f, 0.0f, 0.0f);
    check_point(f.at<Vector3>(f.buffer_address(3, 0)), 1000.5f, 0.0f, 0.0f);
    check_box(f.set(3).box, {1000.5f, 0.0f, 0.0f}, {1000.5f, 0.0f, 0.0f});

    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == cell_before);
    CHECK(test_support::same_bits(f.current(), before));
    // Three levels deep: the pushes wrote the three slots after the current one, and the deepest holds the
    // grandchild's or node 5's matrix (node 5 under node 2 was the last at that depth).
    CHECK(f.matrix_at(cell_before + 3 * 64).m[3][0] == 127.5f);
}

TEST_CASE("collision tree: move_tree of a null node does nothing; move_tree_at walks the tree's root") {
    TreeFixture f;
    // A current matrix that is not all zeros, so a push would show in the next slot (the fixture's memory is zeroed).
    f.current() = {{{2, 0, 0, 0}, {0, 3, 0, 0}, {0, 0, 4, 0}, {10, 20, 30, 1}}};
    const uint32_t cell_before = f.at<uint32_t>(MatrixFixture::kCell);
    c::move_tree(nullptr);
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == cell_before);   // no unbalanced push
    CHECK(f.dword(cell_before + 64) == 0u);                        // and no push at all: the next slot is untouched
    f.make_set(0, 0, {{1.0f, 2.0f, 3.0f}});
    f.make_node(0, {10.0f, 20.0f, 30.0f}, 1.0f, 0);
    f.current() = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
    constexpr xmem::GuestAddr kTree = TreeFixture::kSpare + 0x1C00;
    f.at<c::Tree>(kTree).root = xmem::GuestPtr<c::TreeNode>::at(f.node_address(0));
    c::move_tree_at(&f.at<c::Tree>(kTree));
    check_box(f.set(0).box, {11.0f, 22.0f, 33.0f}, {11.0f, 22.0f, 33.0f});
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == cell_before);
}

