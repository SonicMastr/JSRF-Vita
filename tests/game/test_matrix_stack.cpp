// MMATRIX's stack functions (spec M9 §4, plan Task 7): identity, load and store, push and pop, the translation row,
// transpose, and saving and restoring the stack, on guest memory laid out as the game's (matrix_fixture.h).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;
using test_support::numbered_matrix;
using test_support::same_bits;

namespace {

const mx::Matrix kIdentity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};

}  // namespace

TEST_CASE("matrix: the current matrix is the one the current cell names") {
    MatrixFixture f;
    CHECK(&mx::current() == &f.matrix_at(MatrixFixture::kFirst));
    CHECK(mx::current_matrix() == &f.matrix_at(MatrixFixture::kFirst));
    // Another cell (as restore_stack can install) is followed.
    f.at<uint32_t>(0x00264C20) = MatrixFixture::kBlock + 0x200;
    f.at<uint32_t>(mx::kCurrentCellPointer) = 0x00264C20;
    CHECK(mx::current_matrix() == &f.matrix_at(MatrixFixture::kBlock + 0x200));
}

TEST_CASE("matrix: load_identity, and reset_rotation keeps the translation row") {
    MatrixFixture f;
    f.current() = numbered_matrix();
    mx::load_identity();
    CHECK(same_bits(f.current(), kIdentity));

    f.current() = numbered_matrix();
    mx::reset_rotation();
    mx::Matrix want = kIdentity;
    std::memcpy(want.m[3], numbered_matrix().m[3], sizeof want.m[3]);
    CHECK(same_bits(f.current(), want));
}

TEST_CASE("matrix: load and store copy all 64 bytes as bits, from and to any alignment") {
    MatrixFixture f;
    mx::Matrix source = numbered_matrix();
    const uint32_t quiet_nan = 0x7FC01234;   // an odd bit pattern survives the copy
    std::memcpy(&source.m[2][1], &quiet_nan, 4);
    const xmem::GuestAddr unaligned = MatrixFixture::kSpare + 4;
    f.write(unaligned, &source, sizeof source);
    mx::load(xmem::host<mx::Matrix>(unaligned));
    CHECK(same_bits(f.current(), source));

    mx::Matrix* out = xmem::host<mx::Matrix>(MatrixFixture::kSpare + 0x108);
    mx::store(out);
    CHECK(same_bits(*out, source));
}

TEST_CASE("matrix: push copies the current matrix into the next slot, push_identity starts identity, pop goes back") {
    MatrixFixture f;
    f.current() = numbered_matrix();
    mx::push();
    CHECK(f.dword(MatrixFixture::kCell) == MatrixFixture::kFirst + 64);
    CHECK(same_bits(f.current(), numbered_matrix()));
    f.current() = numbered_matrix(9.0f);
    mx::push_identity();
    CHECK(f.dword(MatrixFixture::kCell) == MatrixFixture::kFirst + 128);
    CHECK(same_bits(f.current(), kIdentity));
    mx::pop();
    CHECK(same_bits(f.current(), numbered_matrix(9.0f)));
    mx::pop();
    CHECK(f.dword(MatrixFixture::kCell) == MatrixFixture::kFirst);
    CHECK(same_bits(f.current(), numbered_matrix()));
}

TEST_CASE("matrix: get_translation and set_translation work on row 3's x, y and z only") {
    MatrixFixture f;
    f.current() = numbered_matrix();
    mx::Vector3 t = {};
    mx::get_translation(&t);
    CHECK(t.x == f.current().m[3][0]);
    CHECK(t.y == f.current().m[3][1]);
    CHECK(t.z == f.current().m[3][2]);

    const mx::Vector3 moved = {-1.5f, 2.0f, 1e-40f};
    mx::set_translation(&moved);
    CHECK(std::memcmp(f.current().m[3], &moved, 12) == 0);
    CHECK(f.current().m[3][3] == numbered_matrix().m[3][3]);   // w is left alone
    CHECK(f.current().m[2][2] == numbered_matrix().m[2][2]);

    mx::set_translation(nullptr);
    CHECK(f.current().m[3][0] == 0.0f);
    CHECK(f.current().m[3][1] == 0.0f);
    CHECK(f.current().m[3][2] == 0.0f);
    CHECK(f.current().m[3][3] == numbered_matrix().m[3][3]);
}

TEST_CASE("matrix: transpose mirrors the 16 values across the diagonal") {
    MatrixFixture f;
    const mx::Matrix m = numbered_matrix();
    f.current() = m;
    mx::transpose();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) CHECK(f.current().m[r][c] == m.m[c][r]);
}

TEST_CASE("matrix: save_stack records the stack's addresses at 0x00264BF8, restore_stack puts them back") {
    MatrixFixture f;
    mx::SavedStack* saved = mx::save_stack();
    CHECK(saved == xmem::host<mx::SavedStack>(0x00264BF8));
    CHECK(f.dword(0x00264BF8) == 0x00000200u);
    CHECK(f.dword(0x00264BFC) == MatrixFixture::kCell);   // the value of 0x00264C04: the current cell
    CHECK(f.dword(0x00264C00) == MatrixFixture::kBlock);

    const mx::SavedStack other = {0x00000200, 0x00264C20, 0x00265800};
    CHECK(mx::restore_stack(&other) == 0u);
    CHECK(f.dword(mx::kCurrentCellPointer) == 0x00264C20u);
    CHECK(f.dword(mx::kScratchMatrix) == 0x00265800u);

    // A wrong version byte is E_FAIL, non-zero upper bytes are E_UNEXPECTED (checked first); neither changes anything.
    const mx::SavedStack wrong_version = {0x00000300, 0x1, 0x2};
    CHECK(mx::restore_stack(&wrong_version) == 0x80004005u);
    const mx::SavedStack wrong_upper = {0x00010300, 0x1, 0x2};
    CHECK(mx::restore_stack(&wrong_upper) == 0x8000FFFFu);
    const mx::SavedStack byte0_ignored = {0x000002FF, 0x00264C10, MatrixFixture::kBlock};
    CHECK(mx::restore_stack(&byte0_ignored) == 0u);
    CHECK(f.dword(mx::kCurrentCellPointer) == 0x00264C10u);
}
