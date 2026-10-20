// MMATRIX's stack functions (spec M9 §4, plan Task 7): identity, load and store, push and pop, the translation row,
// transpose, and saving and restoring the stack, on guest memory laid out as the game's (matrix_fixture.h); and
// creating and destroying the stack over the fake kernel (spec M11 §4 item 10).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include "kernel_fake.h"
#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;
using test_support::numbered_matrix;
using test_support::same_bits;

namespace {

const mx::Matrix kIdentity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}};
const mx::Matrix kZero = {};

// The stack's globals (0x00264C04-0x00264C10) and the fake kernel's memory from 0x00280000, for create and destroy.
class KernelFixture : public test_support::GuestMemory {
  public:
    static constexpr xmem::GuestAddr kBlock = 0x00280000;   // the fake kernel's first reservation

    KernelFixture() : GuestMemory(0x00264000, 0x00300000), kernel(*this, 0x00280000, 0x00300000) {}
    mx::Matrix& matrix_at(xmem::GuestAddr address) { return at<mx::Matrix>(address); }

    test_support::FakeKernel kernel;
};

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

TEST_CASE("matrix: create_stack allocates the depth rounded up to even, plus two, and starts the stack at identity") {
    KernelFixture f;
    CHECK(mx::create_stack(15) == 0u);
    // 16 matrices and two more: 0x480 bytes.
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00000000 0x00000480 0x00003000 0x00000004"});
    CHECK(f.at<uint32_t>(mx::kStackBlock) == KernelFixture::kBlock);
    CHECK(f.at<uint32_t>(mx::kScratchMatrix) == KernelFixture::kBlock);
    CHECK(f.at<uint32_t>(mx::kCurrentCellPointer) == mx::kCurrentCell);
    CHECK(f.at<uint32_t>(mx::kCurrentCell) == KernelFixture::kBlock + 0x80);
    CHECK(same_bits(f.matrix_at(KernelFixture::kBlock), kZero));          // the scratch matrix, as allocated
    CHECK(same_bits(f.matrix_at(KernelFixture::kBlock + 0x40), kZero));   // the spare one
    for (uint32_t i = 0; i < 16; ++i) CHECK(same_bits(f.matrix_at(KernelFixture::kBlock + 0x80 + i * 0x40), kIdentity));
    CHECK(f.at<uint32_t>(KernelFixture::kBlock + 0x480) == 0u);   // nothing past the block
    CHECK(&mx::current() == &f.matrix_at(KernelFixture::kBlock + 0x80));
}

TEST_CASE("matrix: create_stack of depth 0 makes the two extra matrices only") {
    KernelFixture f;
    CHECK(mx::create_stack(0) == 0u);
    CHECK(f.kernel.calls == std::vector<std::string>{"allocate 0x00000000 0x00000080 0x00003000 0x00000004"});
    CHECK(f.at<uint32_t>(mx::kCurrentCell) == KernelFixture::kBlock + 0x80);
    CHECK(f.at<uint32_t>(KernelFixture::kBlock + 0x80) == 0u);
}

TEST_CASE("matrix: create_stack returns E_OUTOFMEMORY and changes no global when VirtualAlloc fails") {
    KernelFixture f;
    f.at<uint32_t>(mx::kCurrentCellPointer) = 0x11111111;
    f.kernel.fail_next_allocate = test_support::FakeKernel::kNoMemory;
    CHECK(mx::create_stack(4) == 0x8007000Eu);
    CHECK(f.at<uint32_t>(mx::kCurrentCellPointer) == 0x11111111u);
    CHECK(f.at<uint32_t>(mx::kStackBlock) == 0u);
}

TEST_CASE("matrix: destroy_stack releases the block and clears its globals, but not the current cell") {
    KernelFixture f;
    REQUIRE(mx::create_stack(2) == 0u);
    f.kernel.calls.clear();
    CHECK(mx::destroy_stack() == 1u);
    CHECK(f.kernel.calls == std::vector<std::string>{"free 0x00280000 0x00000000 0x00008000"});
    CHECK(f.kernel.reservations().empty());
    CHECK(f.at<uint32_t>(mx::kStackBlock) == 0u);
    CHECK(f.at<uint32_t>(mx::kScratchMatrix) == 0u);
    CHECK(f.at<uint32_t>(mx::kCurrentCellPointer) == 0u);
    CHECK(f.at<uint32_t>(mx::kCurrentCell) == KernelFixture::kBlock + 0x80);
    // Again: no block, so no VirtualFree, and EAX is the 0 read.
    f.kernel.calls.clear();
    f.at<uint32_t>(mx::kScratchMatrix) = 0x22222222;
    CHECK(mx::destroy_stack() == 0u);
    CHECK(f.kernel.calls.empty());
    CHECK(f.at<uint32_t>(mx::kScratchMatrix) == 0u);
}

TEST_CASE("M19-D4: init_thread_stack lays out a thread's copy of the stack globals as create_stack lays out its own") {
    MatrixFixture f;
    constexpr xmem::GuestAddr kGlobals = 0x00266000, kBlock = 0x00266100;
    mx::init_thread_stack(kGlobals, kBlock, 15);   // rounded up to 16 matrices, as create_stack rounds
    const auto at = [](xmem::GuestAddr original) { return kGlobals + (original - mx::kStackGlobalsBegin); };
    CHECK(f.at<uint32_t>(at(mx::kCurrentCellPointer)) == at(mx::kCurrentCell));   // its own cell, not 0x00264C10
    CHECK(f.at<uint32_t>(at(mx::kCurrentCell)) == kBlock + 0x80);   // the first stack matrix, after scratch and spare
    CHECK(f.at<uint32_t>(at(mx::kScratchMatrix)) == kBlock);
    CHECK(f.at<uint32_t>(at(mx::kStackBlock)) == kBlock);
    CHECK(f.at<uint32_t>(at(mx::kSavedStack)) == 0);
    for (uint32_t i = 0; i < 16; ++i) CHECK(same_bits(f.matrix_at(kBlock + 0x80 + i * 0x40), kIdentity));
}

TEST_CASE("M19-D4: the copy's thread has a matrix stack of its own; the real cell and matrices are untouched") {
    MatrixFixture f;
    constexpr xmem::GuestAddr kGlobals = 0x00266000, kBlock = 0x00266100;
    mx::init_thread_stack(kGlobals, kBlock, mx::kGameStackDepth);
    mx::g_copy_stack_globals = kGlobals;
    f.current() = numbered_matrix();
    const mx::Matrix game_matrix = f.current();
    const uint32_t game_cell = f.at<uint32_t>(MatrixFixture::kCell);

    mx::Matrix* draw_first = nullptr;
    mx::Matrix* draw_pushed = nullptr;
    mx::Matrix* draw_popped = nullptr;
    mx::Matrix draw_loaded{};
    std::thread draw([&] {
        xmem::set_thread_tag(xmem::kMatrixCopyTag);
        draw_first = mx::current_matrix();
        mx::push();
        draw_pushed = mx::current_matrix();
        const mx::Matrix source = numbered_matrix();
        mx::load(&source);
        draw_loaded = *mx::current_matrix();
        mx::pop();
        draw_popped = mx::current_matrix();
    });
    draw.join();
    mx::g_copy_stack_globals = 0;

    CHECK(draw_first == &f.matrix_at(kBlock + 0x80));
    CHECK(draw_pushed == &f.matrix_at(kBlock + 0xC0));
    CHECK(same_bits(draw_loaded, numbered_matrix()));
    CHECK(draw_popped == draw_first);
    CHECK(same_bits(*draw_first, kIdentity));   // push copied it; load wrote the pushed slot only
    // The game thread's stack: the same cell, the same current matrix, its bits unchanged.
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == game_cell);
    CHECK(mx::current_matrix() == &f.matrix_at(MatrixFixture::kFirst));
    CHECK(same_bits(f.current(), game_matrix));
}

TEST_CASE("M19-D4: copy_thread_stack gives the copy the real stack's depth, cells and scratch matrix") {
    MatrixFixture f;
    f.at<uint32_t>(mx::kStackBlock) = MatrixFixture::kBlock;
    constexpr xmem::GuestAddr kGlobals = 0x0026E000, kDrawBlock = 0x0026E100;   // in the fixture's spare room
    mx::init_thread_stack(kGlobals, kDrawBlock, mx::kGameStackDepth);
    // The game thread one push deep, with its two cells and the scratch matrix all different.
    f.current() = numbered_matrix();
    mx::push();
    mx::Matrix second = numbered_matrix();
    second.m[3][3] = 7.0f;
    mx::load(&second);
    mx::Matrix scratch = numbered_matrix();
    scratch.m[0][0] = -1.0f;
    f.matrix_at(MatrixFixture::kBlock) = scratch;
    REQUIRE(mx::copy_thread_stack(mx::kStackGlobalsBegin, kGlobals, mx::kGameStackDepth));
    const auto at = [](xmem::GuestAddr original) { return kGlobals + (original - mx::kStackGlobalsBegin); };
    CHECK(f.at<uint32_t>(at(mx::kCurrentCell)) == kDrawBlock + 0x80 + 0x40);   // the same depth
    CHECK(f.at<uint32_t>(at(mx::kCurrentCellPointer)) == at(mx::kCurrentCell));
    CHECK(same_bits(f.matrix_at(kDrawBlock + 0x80), numbered_matrix()));
    CHECK(same_bits(f.matrix_at(kDrawBlock + 0xC0), second));
    CHECK(same_bits(f.matrix_at(kDrawBlock), scratch));
    // The draw thread pops to its copy of the game's first cell; the game thread's stack stays one deep.
    mx::g_copy_stack_globals = kGlobals;
    mx::Matrix* popped = nullptr;
    std::thread draw([&] {
        xmem::set_thread_tag(xmem::kMatrixCopyTag);
        mx::pop();
        popped = mx::current_matrix();
    });
    draw.join();
    mx::g_copy_stack_globals = 0;
    CHECK(popped == &f.matrix_at(kDrawBlock + 0x80));
    CHECK(f.at<uint32_t>(MatrixFixture::kCell) == MatrixFixture::kFirst + 0x40);
}

TEST_CASE("M19-D4: copy_thread_stack refuses a swapped stack and one deeper than the copy, and copies nothing") {
    MatrixFixture f;
    f.at<uint32_t>(mx::kStackBlock) = MatrixFixture::kBlock;
    constexpr xmem::GuestAddr kGlobals = 0x0026E000, kDrawBlock = 0x0026E100;
    mx::init_thread_stack(kGlobals, kDrawBlock, 1);   // two matrices: depth 0 and 1
    const auto at = [](xmem::GuestAddr original) { return kGlobals + (original - mx::kStackGlobalsBegin); };
    mx::push();
    mx::push();   // depth 2
    CHECK_FALSE(mx::copy_thread_stack(mx::kStackGlobalsBegin, kGlobals, 1));
    CHECK(f.at<uint32_t>(at(mx::kCurrentCell)) == kDrawBlock + 0x80);
    mx::pop();
    mx::pop();
    // The cell pointer names another stack's cell (a stack swapped in, as restore_stack does): refused.
    f.at<uint32_t>(mx::kCurrentCellPointer) = 0x0026E800;
    CHECK_FALSE(mx::copy_thread_stack(mx::kStackGlobalsBegin, kGlobals, 1));
    CHECK(f.at<uint32_t>(at(mx::kCurrentCell)) == kDrawBlock + 0x80);
}

TEST_CASE("M19-D4: a saved stack names the real stack's addresses, so each thread restores onto its own stack") {
    // The render library's state blocks (0x00154DC0 saves, 0x00154D70 and 0x00159F80 restore) keep the record's address
    // and restore it later, possibly on the other thread. The draw thread's records hold the game stack's addresses,
    // and the draw thread maps them back to its own; a record naming some other stack is used as it is.
    MatrixFixture f;
    f.at<uint32_t>(mx::kStackBlock) = MatrixFixture::kBlock;
    constexpr xmem::GuestAddr kGlobals = 0x0026E000, kDrawBlock = 0x0026E100;
    mx::init_thread_stack(kGlobals, kDrawBlock, mx::kGameStackDepth);
    const auto at = [](xmem::GuestAddr original) { return kGlobals + (original - mx::kStackGlobalsBegin); };
    mx::g_copy_stack_globals = kGlobals;
    mx::SavedStack* game_saved = mx::save_stack();   // the game thread's record: its own (original) addresses
    CHECK(game_saved->current_cell == MatrixFixture::kCell);
    CHECK(game_saved->scratch == MatrixFixture::kBlock);
    mx::SavedStack draw_saved{};
    uint32_t restored = 1, foreign = 1;
    xmem::GuestAddr cell_after = 0, scratch_after = 0, cell_after_foreign = 0;
    std::thread draw([&] {
        xmem::set_thread_tag(xmem::kMatrixCopyTag);
        draw_saved = *mx::save_stack();
        restored = mx::restore_stack(game_saved);
        cell_after = f.at<uint32_t>(at(mx::kCurrentCellPointer));
        scratch_after = f.at<uint32_t>(at(mx::kScratchMatrix));
        const mx::SavedStack other = {0x00000200, 0x00264C20, 0x00265800};   // another stack: used as it is
        foreign = mx::restore_stack(&other);
        cell_after_foreign = f.at<uint32_t>(at(mx::kCurrentCellPointer));
    });
    draw.join();
    mx::g_copy_stack_globals = 0;
    // Saved on the draw thread: the game stack's equivalents of its own cell variable and scratch matrix.
    CHECK(draw_saved.current_cell == MatrixFixture::kCell);
    CHECK(draw_saved.scratch == MatrixFixture::kBlock);
    // Restored on the draw thread: its own cell variable and scratch matrix, not the game thread's.
    CHECK(restored == 0u);
    CHECK(cell_after == at(mx::kCurrentCell));
    CHECK(scratch_after == kDrawBlock);
    CHECK(foreign == 0u);
    CHECK(cell_after_foreign == 0x00264C20u);
    // The game thread's globals are untouched.
    CHECK(f.dword(mx::kCurrentCellPointer) == MatrixFixture::kCell);
}
