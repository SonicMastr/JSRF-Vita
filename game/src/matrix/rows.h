#pragma once
// Rows of a matrix as Float4s (spec M9-D5): the original holds each row in one XMM register. `V` is Float4, or
// Float4Unchecked for the fast path (spec M18-D8, float4.h).
#include <cstring>

#include "game/float4.h"
#include "matrix/matrix.h"

namespace game::matrix {

// Row r of a matrix the original reads with MOVAPS: the matrix stack's, 16-byte aligned (matrix.h).
template <typename V = Float4>
inline V row(const Matrix& m, int r) {
    return V::load(m.m[r]);
}

// Row r of a matrix the original reads with MOVUPS, which may lie at any address. It is copied out with memcpy, so
// no load of V touches it: Float4ScalarUnchecked's float loads are VLDRs on ARMv7, which fault on an address that is
// not a multiple of 4 (float4.h).
template <typename V>
inline V row_any_alignment(const Matrix& m, int r) {
    float lanes[4];
    std::memcpy(lanes, m.m[r], sizeof lanes);
    return V::load(lanes);
}

template <typename V>
inline void set_row(Matrix& m, int r, const V& value) {
    value.store(m.m[r]);
}

}  // namespace game::matrix
