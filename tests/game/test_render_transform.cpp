// The render library's transform functions (game/src/render/transform.cpp, spec M20): the matrix transpose, the
// transform copy and the transform setter, and the state forwarders.
#include <doctest/doctest.h>

#include <vector>

#include "render/render.h"
#include "render_fixture.h"

namespace rn = game::render;
using namespace render_test;

namespace {

constexpr xmem::GuestAddr kMatrixA = 0x00275000;
constexpr xmem::GuestAddr kMatrixB = 0x00275100;

void fill_cells(Fixture& f, xmem::GuestAddr matrix, uint32_t first) {
    for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(matrix + 4 * i) = first + i;
}

}  // namespace

TEST_CASE("transpose_matrix swaps the six mirrored pairs and leaves the diagonal") {
    Fixture f;
    fill_cells(f, kMatrixA, 100);
    rn::transpose_matrix(xmem::host<rn::Matrix4>(kMatrixA));
    for (uint32_t row = 0; row < 4; ++row) {
        for (uint32_t col = 0; col < 4; ++col) {
            CHECK(f.at<uint32_t>(kMatrixA + 4 * (row * 4 + col)) == 100 + col * 4 + row);
        }
    }
}

TEST_CASE("copy_transposed_transform copies the matrix the object's chain names, transposed") {
    Fixture f;
    // [self + 0x64] -> a link whose first dword is the matrix address (the chain 0x00154360 reads).
    constexpr xmem::GuestAddr kLink = 0x00275200;
    f.at<uint32_t>(kObject + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kMatrixA;
    fill_cells(f, kMatrixA, 0x40000000);
    rn::copy_transposed_transform(kObject, xmem::host<rn::Matrix4>(kMatrixB));
    CHECK(f.at<uint32_t>(kMatrixB) == 0x40000000u);            // cell 0 stays
    CHECK(f.at<uint32_t>(kMatrixB + 4) == 0x40000004u);        // cell 1 is the source's cell 4
    CHECK(f.at<uint32_t>(kMatrixB + 0x1C) == 0x4000000Du);     // cell 7 is the source's cell 13
    CHECK(f.at<uint32_t>(kMatrixB + 0x3C) == 0x4000000Fu);     // cell 15 stays
    CHECK(f.at<uint32_t>(kMatrixA + 4) == 0x40000001u);        // the source is not changed
    CHECK(f.calls.empty());
}

TEST_CASE("set_transform with -1 sets the matrix the object holds") {
    Fixture f;
    constexpr xmem::GuestAddr kLink = 0x00275200;
    f.at<uint32_t>(kObject + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kMatrixA;
    CHECK(rn::set_transform(kObject, 3, 0xFFFFFFFFu) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].target == rn::xdk::kSetTransform);
    CHECK(f.calls[0].convention == g::Convention::Stdcall);
    CHECK(f.calls[0].args == std::vector<uint32_t>{3, kMatrixA});
}

TEST_CASE("set_transform with 0 sets the identity matrix") {
    Fixture f;
    CHECK(rn::set_transform(kObject, 2, 0) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, 0x0022E700});
}

TEST_CASE("set_transform sets other states' matrices as given and keeps a copy of the view matrix") {
    Fixture f;
    fill_cells(f, kMatrixA, 7);
    CHECK(rn::set_transform(kObject, 2, kMatrixA) == 0);
    REQUIRE(f.calls.size() == 1);
    CHECK(f.calls[0].args == std::vector<uint32_t>{2, kMatrixA});
    CHECK(f.at<uint32_t>(0x00264EF8) == 0u);   // not copied for state 2
    CHECK(rn::set_transform(kObject, 1, kMatrixA) == 0);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[1].args == std::vector<uint32_t>{1, kMatrixA});
    for (uint32_t i = 0; i < 16; ++i) CHECK(f.at<uint32_t>(0x00264EF8 + 4 * i) == 7 + i);
}

TEST_CASE("the state forwarders add their bias and call the object's own slot 0x6C") {
    Fixture f;
    CHECK(rn::forward_state_plus_6(kObject, 1, 0x99) == 0x1001u);
    CHECK(rn::forward_state_plus_2(kOther, 10, 0x77) == 0x1002u);
    REQUIRE(f.calls.size() == 2);
    CHECK(f.calls[0].target == slot_target(kObjectSlots, 0x6C));
    CHECK(f.calls[0].args == std::vector<uint32_t>{kObject, 7, 0x99});
    CHECK(f.calls[1].target == slot_target(kOtherSlots, 0x6C));
    CHECK(f.calls[1].args == std::vector<uint32_t>{kOther, 12, 0x77});
}

// --- Spec M22-R8: the hoisted pointer reads and the fused transpose ---

namespace {

// The original's loop, written as the disassembly reads: both pointers read again for every cell, the cell stored, then
// 0x00154250's six swaps. The model the hoisted version must equal on every layout, overlapping ones included.
void original_copy_transposed(xmem::GuestAddr self, xmem::GuestAddr out) {
    for (uint32_t i = 0; i < 16; ++i) {
        const xmem::GuestAddr link = *xmem::host<uint32_t>(self + 0x64);
        const xmem::GuestAddr source = *xmem::host<uint32_t>(link);
        *xmem::host<uint32_t>(out + 4 * i) = *xmem::host<uint32_t>(source + 4 * i);
    }
    rn::transpose_matrix(xmem::host<rn::Matrix4>(out));
}

}  // namespace

TEST_CASE("copy_transposed_transform with a destination apart from the chain stores out[4c + r] = in[4r + c]") {
    Fixture f;
    constexpr xmem::GuestAddr kLink = 0x00275200;
    f.at<uint32_t>(kObject + 0x64) = kLink;
    f.at<uint32_t>(kLink) = kMatrixA;
    fill_cells(f, kMatrixA, 0x10);
    rn::copy_transposed_transform(kObject, xmem::host<rn::Matrix4>(kMatrixB));
    for (uint32_t c = 0; c < 4; ++c)
        for (uint32_t r = 0; r < 4; ++r) CHECK(f.at<uint32_t>(kMatrixB + 4 * (4 * c + r)) == 0x10u + 4 * r + c);
}

TEST_CASE("copy_transposed_transform equals the original's per-cell loop where the destination overlaps what it reads") {
    constexpr xmem::GuestAddr kLink = 0x00275200;
    constexpr xmem::GuestAddr kFirst = kObject, kBytes = 0x6000;   // kObject .. the matrices: all the memory the cases touch
    // Each case places `out` over the pointer word [self + 0x64], over [link], over the matrix, or exactly on it; the
    // original re-reads the pointers after its own stores, so a hoisted read would give other bytes here.
    const xmem::GuestAddr outs[] = {kObject + 0x64 - 8, kObject + 0x64 - 60, kLink - 4, kLink - 36, kMatrixA - 4,
                                    kMatrixA + 4 * 5,   kMatrixA,           kMatrixA - 60,       kMatrixB};
    for (xmem::GuestAddr out : outs) {
        INFO("out = " << out);
        const auto setup = [&](Fixture& f) {
            f.at<uint32_t>(kObject + 0x64) = kLink;
            f.at<uint32_t>(kLink) = kMatrixA;
            // Cells that look like addresses, so an overwritten pointer sends the original somewhere else.
            for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(kMatrixA + 4 * i) = kMatrixA + 4 * ((i * 7 + 3) % 16);
        };
        const auto snapshot = [&](Fixture&) {
            return std::vector<uint8_t>(xmem::host<uint8_t>(kFirst), xmem::host<uint8_t>(kFirst) + kBytes);
        };
        std::vector<uint8_t> expected, actual;
        {
            Fixture f;
            setup(f);
            original_copy_transposed(kObject, out);
            expected = snapshot(f);
        }
        {
            Fixture f;
            setup(f);
            rn::copy_transposed_transform(kObject, xmem::host<rn::Matrix4>(out));
            actual = snapshot(f);
        }
        CHECK(actual == expected);
    }
}

TEST_CASE("get_transform's fused transposed copy equals the copy and the six swaps, also over its own source") {
    constexpr xmem::GuestAddr kOutputs[] = {0x0027C000, 0x00264EF8 + 4 * 3, 0x00264EF8};
    for (xmem::GuestAddr out : kOutputs) {
        INFO("out = " << out);
        std::vector<uint8_t> expected, actual;
        const auto setup = [](Fixture& f) {
            for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(0x00264EF8 + 4 * i) = 100 + i;
        };
        for (std::vector<uint8_t>* result : {&expected, &actual}) {
            Fixture f;
            setup(f);
            if (result == &expected) {
                for (uint32_t i = 0; i < 16; ++i) f.at<uint32_t>(out + 4 * i) = f.at<uint32_t>(0x00264EF8 + 4 * i);
                rn::transpose_matrix(xmem::host<rn::Matrix4>(out));
            } else {
                rn::get_transform(0, 1, out, 1);
            }
            result->assign(xmem::host<uint8_t>(0x00264E00), xmem::host<uint8_t>(0x00264E00) + 0x400);
            const uint8_t* far = xmem::host<uint8_t>(0x0027C000);
            result->insert(result->end(), far, far + 64);
        }
        CHECK(actual == expected);
    }
}
