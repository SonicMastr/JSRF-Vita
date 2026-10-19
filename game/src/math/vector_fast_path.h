#pragma once
// The math library's share of the fast path of spec M18-D8 (the argument is in game/float4.h, after
// Float4Unchecked): the sum of squares behind the lengths, distances and normalizations, and the normalizations'
// products, computed in plain arithmetic of the type F and tested for NaN once; only a NaN computes them again with
// SSE's NaN rule after each operation (M15-D13), which then decides its bits. A result that is not NaN had no NaN on
// its way, so the rule changed nothing.
//
// vector.cpp runs them with F = float. They are templates on F so that tests/game/test_math_vector.cpp can also run them
// with a float whose NaN results are deliberately wrong: a missing recomputation then stores a value the per-operation
// chain never gives, on every target, where with float it shows only on ARM (whose invalid operations give a positive
// NaN) or when a compiler swaps a commutative operation's operands.
#include "game/float4.h"
#include "math/math.h"

namespace game::math::fast_path {
// Internal linkage, as these had while they lived in vector.cpp: GCC inlines a function local to its file that is
// called once, but not a template instance it must share across files.
namespace {

inline bool is_nan(float f) {
    return detail::float_is_nan_bits(detail::float_bits(f));
}

// (x*x + y*y) + z*z, as the original sums its squares (MULSS, ADDSS).
template <typename F>
float squared_length(float x, float y, float z) {
    const F fx = x, fy = y, fz = z;
    const float fast = float((fx * fx + fy * fy) + fz * fz);
    if (!is_nan(fast)) return fast;
    return sse_add(sse_add(sse_multiply(x, x), sse_multiply(y, y)), sse_multiply(z, z));
}

// (v.x * r, v.y * r, v.z * r), MULSS each. A zero vector's normalization reaches 0 * infinity here, where ARM's raw
// multiply gives a positive NaN instead of SSE's indefinite (M15-D13).
template <typename F>
Vector3 scaled(const Vector3& v, float r) {
    const F fr = r;
    const Vector3 fast = {float(F(v.x) * fr), float(F(v.y) * fr), float(F(v.z) * fr)};
    if (!(int(is_nan(fast.x)) | int(is_nan(fast.y)) | int(is_nan(fast.z)))) return fast;
    return {sse_multiply(v.x, r), sse_multiply(v.y, r), sse_multiply(v.z, r)};
}

}  // namespace
}  // namespace game::math::fast_path
