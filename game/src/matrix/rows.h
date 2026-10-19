#pragma once
// Rows of a matrix as Float4s (spec M9-D5): the original holds each row in one XMM register. `V` is Float4, or
// Float4Unchecked for the fast path (spec M18-D8, float4.h).
#include "game/float4.h"
#include "matrix/matrix.h"

namespace game::matrix {

template <typename V = Float4>
inline V row(const Matrix& m, int r) {
    return V::load(m.m[r]);
}

template <typename V>
inline void set_row(Matrix& m, int r, const V& value) {
    value.store(m.m[r]);
}

}  // namespace game::matrix
