#pragma once
// Rows of a matrix as Float4s (spec M9-D5): the original holds each row in one XMM register.
#include "game/float4.h"
#include "matrix/matrix.h"

namespace game::matrix {

inline Float4 row(const Matrix& m, int r) {
    return Float4::load(m.m[r]);
}

inline void set_row(Matrix& m, int r, const Float4& value) {
    value.store(m.m[r]);
}

}  // namespace game::matrix
