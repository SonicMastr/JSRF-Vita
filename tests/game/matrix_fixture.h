#pragma once
// Guest memory for the MMATRIX tests (spec M9 §4, M10 §4): the globals from 0x001C0000 (the constants of the look-at
// and the angles) to past 0x00264C10, and a stack block, as 0x001BB690 sets them up. The block sits at 0x00265000 here
// (the game allocates it with VirtualAlloc); its first two matrices are the scratch matrix and a spare one, and the
// current cell starts at the third (block + 0x80), as in the original.
#include <cstdint>
#include <cstring>

#include "guest_memory.h"
#include "matrix/matrix.h"

namespace test_support {

class MatrixFixture : public GuestMemory {
  public:
    static constexpr xmem::GuestAddr kCell = 0x00264C10;
    static constexpr xmem::GuestAddr kBlock = 0x00265000;
    static constexpr xmem::GuestAddr kFirst = kBlock + 0x80;
    static constexpr xmem::GuestAddr kTable = 0x00266000;   // the angle table: 4,096 (sin, cos) pairs, 32 KB
    static constexpr xmem::GuestAddr kSpare = 0x0026E000;   // room for a test's own vectors and matrices

    static constexpr xmem::GuestAddr kOneVectorPointer = 0x0022E5B0;   // holds the address of a 16-byte vector
    static constexpr xmem::GuestAddr kOneVector = 0x0022E5A0;          // where the test puts that vector

    static constexpr xmem::GuestAddr kRotationPointer = 0x0022E600;   // look_at's rotation matrix's address
    static constexpr xmem::GuestAddr kRotation = 0x0026F000;          // where the test puts that matrix

    MatrixFixture() : GuestMemory(0x001C0000, 0x00270000) {
        at<uint32_t>(game::matrix::kCurrentCellPointer) = kCell;
        at<uint32_t>(kCell) = kFirst;
        at<uint32_t>(game::matrix::kScratchMatrix) = kBlock;
        at<uint32_t>(game::matrix::kAngleTable) = kTable;
        at<uint32_t>(kOneVectorPointer) = kOneVector;
        at<uint32_t>(kRotationPointer) = kRotation;
        for (int i = 0; i < 4; ++i) at<float>(kOneVector + 4 * i) = 1.0f;
    }

    // Sets the table entry a binary angle selects ((angle >> 4) & 0xFFF) to (sin, cos).
    void set_angle(int32_t angle, float sin, float cos) {
        const xmem::GuestAddr entry = kTable + ((uint32_t(angle) >> 4) & 0xFFF) * 8;
        at<float>(entry) = sin;
        at<float>(entry + 4) = cos;
    }

    game::matrix::Matrix& matrix_at(xmem::GuestAddr address) { return at<game::matrix::Matrix>(address); }
    game::matrix::Matrix& current() { return matrix_at(at<uint32_t>(kCell)); }
};

// A matrix whose 16 values are all different and not exactly representable sums of each other: start, start + step, ...
inline game::matrix::Matrix numbered_matrix(float start = 1.25f, float step = 0.375f) {
    game::matrix::Matrix m;
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) m.m[r][c] = start + step * float(r * 4 + c);
    return m;
}

inline bool same_bits(const game::matrix::Matrix& a, const game::matrix::Matrix& b) {
    return std::memcmp(&a, &b, sizeof a) == 0;
}

}  // namespace test_support
