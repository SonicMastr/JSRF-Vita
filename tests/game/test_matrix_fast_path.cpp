// The matrix library's fast path (spec M18-D8, float4.h): every function that computes with Float4Unchecked and tests
// its results for NaN once must store exactly what the per-operation path stores. Each test runs a function over many
// matrices and inputs drawn from ordinary floats and from special values (NaNs of both signs with payloads, quiet and
// signalling, infinities whose sums and products are invalid, signed zeros, denormals and values whose products
// underflow), and compares every stored bit with a reference written here: the original's expression, in its grouping
// and operand order, evaluated one operation at a time with Float4 (SSE's NaN rule after every operation, on this
// target's backend) and with Float4Scalar (the scalar reference, which is SSE's semantics everywhere). ARMv7's NEON
// backend flushes denormals (spec M9-D5), so it is compared with Float4 only.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "game/float4.h"
#include "matrix/fast_path.h"
#include "matrix_fixture.h"

namespace mx = game::matrix;
using test_support::MatrixFixture;

namespace {

float from_bits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, sizeof f);
    return f;
}

uint32_t bits_of(float f) {
    uint32_t bits;
    std::memcpy(&bits, &f, sizeof bits);
    return bits;
}

// Values whose meetings exercise every rule: two NaNs in one operation (SSE keeps the first operand's), a NaN and a
// number, 0 * inf and inf - inf (SSE's negative indefinite 0xFFC00000, where ARM gives the positive 0x7FC00000),
// -0 + -0 and -0 + 0, denormal inputs, products that underflow to denormals or zero, and large values that overflow.
const uint32_t kSpecials[] = {
    0x7FC00000, 0xFFC00000, 0x7FC12345, 0xFFE54321, 0x7F812345, 0xFF800001,   // NaNs: quiet, signalling
    0x7F800000, 0xFF800000,                                                   // infinities
    0x00000000, 0x80000000,                                                   // signed zeros
    0x00000001, 0x807FFFFF, 0x00400000, 0x00800000, 0x80800000,               // denormals, the smallest normals
    0x1E3CE508, 0x9E3CE508,                                                   // +-1e-20: products underflow
    0x7F7FFFFF, 0x60AD78EC,                                                   // the largest float, 1e20
    0x4CBEBC20, 0x3F800000, 0xBF800000, 0x3EAAAAAB,                           // 1e8, 1, -1, 1/3
};
constexpr int kSpecialCount = sizeof kSpecials / sizeof kSpecials[0];

// A fixed LCG, so every run and every target draws the same values.
class Values {
  public:
    // One value in `special_one_in` is special; the rest are ordinary floats of either sign between 2^-8 and 2^8,
    // whose products and sums stay finite (the fast path's case).
    Values(uint32_t seed, uint32_t special_one_in) : state_(seed), special_one_in_(special_one_in) {}

    float next() {
        if (step() % special_one_in_ == 0) return from_bits(kSpecials[step() % kSpecialCount]);
        return ordinary();
    }

    float ordinary() {
        const uint32_t r = step(), m = step();
        const uint32_t exponent = 119 + (m >> 24) % 17;   // 2^-8 to 2^8
        return from_bits((m & 0x80000000u) | (exponent << 23) | (r & 0x007FFFFFu));
    }

    mx::Matrix matrix() {
        mx::Matrix m;
        for (auto& row : m.m)
            for (float& v : row) v = next();
        return m;
    }

  private:
    uint32_t step() {
        state_ = state_ * 1664525u + 1013904223u;
        return state_ ^ (state_ >> 15);
    }
    uint32_t state_;
    uint32_t special_one_in_;
};

// How often a value is special in each pass: never (every result takes the fast path), now and then (a few results
// recompute), and always (most of them do).
const uint32_t kMixes[] = {1u << 30, 7, 2, 1};
constexpr int kCasesPerMix = 400;

// The references: the original's expressions, one operation at a time with V's arithmetic.
template <typename V>
struct Reference {
    static V row(const mx::Matrix& m, int r) { return V::load(m.m[r]); }
    static void set(mx::Matrix& m, int r, const V& v) { v.store(m.m[r]); }

    // 0x001BAA60: row 3 = (x * row0 + row3) + (y * row1 + z * row2).
    static V point(const mx::Matrix& m, float x, float y, float z) {
        return (V::splat(x) * row(m, 0) + row(m, 3)) + (V::splat(y) * row(m, 1) + V::splat(z) * row(m, 2));
    }
    // 0x001BAAE0: row 3 = (row3 - x * row0) - (y * row1 + z * row2).
    static V back(const mx::Matrix& m, float x, float y, float z) {
        return (row(m, 3) - V::splat(x) * row(m, 0)) - (V::splat(y) * row(m, 1) + V::splat(z) * row(m, 2));
    }
    // 0x001BAC00: (x * row0 + y * row1) + z * row2.
    static V vector(const mx::Matrix& m, float x, float y, float z) {
        return (V::splat(x) * row(m, 0) + V::splat(y) * row(m, 1)) + V::splat(z) * row(m, 2);
    }
    // 0x001BB2E0, 0x001BB330, 0x001BB380: rows p and q turned: p = c*p + s*q, q = c*q - s*p, from the old rows.
    static void turn(mx::Matrix& m, int p, int q, float cos, float sin) {
        const V c = V::splat(cos), s = V::splat(sin);
        const V np = c * row(m, p) + s * row(m, q), nq = c * row(m, q) - s * row(m, p);
        set(m, p, np);
        set(m, q, nq);
    }
    // (a0 * r0 + a1 * r1) + a2 * r2, and the products' row 3, (a0 * r0 + a1 * r1) + (a2 * r2 + a3 * r3).
    static V combine(const float* a, const V& r0, const V& r1, const V& r2) {
        return (V::splat(a[0]) * r0 + V::splat(a[1]) * r1) + V::splat(a[2]) * r2;
    }
    static V combine4(const float* a, const V& r0, const V& r1, const V& r2, const V& r3) {
        return (V::splat(a[0]) * r0 + V::splat(a[1]) * r1) + (V::splat(a[2]) * r2 + V::splat(a[3]) * r3);
    }
    // 0x001BADB0: current = left * current (affine).
    static void multiply_left(mx::Matrix& m, const mx::Matrix& left) {
        const V c0 = row(m, 0), c1 = row(m, 1), c2 = row(m, 2), c3 = row(m, 3);
        for (int i = 0; i < 3; ++i) set(m, i, combine(left.m[i], c0, c1, c2));
        set(m, 3, combine4(left.m[3], c0, c1, c2, c3));
    }
    // 0x001BAE90: current = current * right (affine).
    static void multiply_right(mx::Matrix& m, const mx::Matrix& right) {
        const V r0 = row(right, 0), r1 = row(right, 1), r2 = row(right, 2), r3 = row(right, 3);
        for (int i = 0; i < 3; ++i) set(m, i, combine(m.m[i], r0, r1, r2));
        set(m, 3, combine4(m.m[3], r0, r1, r2, r3));
    }
    // Rows 0-2 replaced by combine(a[i], old rows 0-2): 0x001BAC70's and 0x001BB7C0's last step.
    static void apply_3x3(mx::Matrix& m, const float a[3][3]) {
        const V r0 = row(m, 0), r1 = row(m, 1), r2 = row(m, 2);
        const V n0 = combine(a[0], r0, r1, r2), n1 = combine(a[1], r0, r1, r2), n2 = combine(a[2], r0, r1, r2);
        set(m, 0, n0);
        set(m, 1, n1);
        set(m, 2, n2);
    }
};

std::string hex(float f) {
    char text[16];
    std::snprintf(text, sizeof text, "0x%08X", static_cast<unsigned>(bits_of(f)));
    return text;
}

void check_same_bits(const float* got, const float* want, int count, const char* what, int which) {
    for (int i = 0; i < count; ++i) {
        if (bits_of(got[i]) != bits_of(want[i])) {
            FAIL(std::string(what) << " case " << which << " value " << i << ": got " << hex(got[i]) << ", want "
                                   << hex(want[i]));
        }
    }
}

void check_matrix(const mx::Matrix& got, const mx::Matrix& want, const char* what, int which) {
    check_same_bits(&got.m[0][0], &want.m[0][0], 16, what, which);
}

void check_vector(const mx::Vector3& got, const float (&want)[4], const char* what, int which) {
    check_same_bits(&got.x, want, 3, what, which);
}

// Runs `run(values, case_index, reference)` for every mix, against both references (Float4Scalar where it is SSE's
// semantics on this target too). `run` checks one case against Reference<V>.
template <typename Run>
void for_each_case(uint32_t seed, Run run) {
    for (uint32_t mix : kMixes) {
        Values values(seed + mix, mix);
        for (int i = 0; i < kCasesPerMix; ++i) run(values, i);
    }
}

#if defined(JSRF_FLOAT4_NEON) && !defined(__aarch64__)
constexpr bool kScalarIsThisTargetsSemantics = false;   // ARMv7 NEON flushes denormals; Float4Scalar does not
#else
constexpr bool kScalarIsThisTargetsSemantics = true;
#endif

}  // namespace

TEST_CASE("matrix fast path: translate, translate_by and transform_point store the per-operation result") {
    MESSAGE("Float4 backend: " << std::string(game::float4_backend()));
    for_each_case(0x1001, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        const float x = values.next(), y = values.next(), z = values.next();
        const mx::Vector3 v = {x, y, z};

        f.current() = start;
        mx::translate(x, y, z);
        mx::Matrix want = start;
        Reference<game::Float4>::set(want, 3, Reference<game::Float4>::point(start, x, y, z));
        check_matrix(f.current(), want, "translate", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            Reference<game::Float4Scalar>::set(scalar, 3, Reference<game::Float4Scalar>::point(start, x, y, z));
            check_matrix(f.current(), scalar, "translate (scalar reference)", i);
        }

        f.current() = start;
        mx::translate_by(&v);
        check_matrix(f.current(), want, "translate_by", i);

        f.current() = start;
        mx::Vector3 out = {};
        mx::transform_point(&out, &v);
        float lanes[4];
        Reference<game::Float4>::point(start, x, y, z).store(lanes);
        check_vector(out, lanes, "transform_point", i);
        if (kScalarIsThisTargetsSemantics) {
            Reference<game::Float4Scalar>::point(start, x, y, z).store(lanes);
            check_vector(out, lanes, "transform_point (scalar reference)", i);
        }
        CHECK(test_support::same_bits(f.current(), start));
    });
}

TEST_CASE("matrix fast path: translate_back_by and transform_vector store the per-operation result") {
    for_each_case(0x2002, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        const mx::Vector3 v = {values.next(), values.next(), values.next()};

        f.current() = start;
        mx::translate_back_by(&v);
        mx::Matrix want = start;
        Reference<game::Float4>::set(want, 3, Reference<game::Float4>::back(start, v.x, v.y, v.z));
        check_matrix(f.current(), want, "translate_back_by", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            Reference<game::Float4Scalar>::set(scalar, 3, Reference<game::Float4Scalar>::back(start, v.x, v.y, v.z));
            check_matrix(f.current(), scalar, "translate_back_by (scalar reference)", i);
        }

        f.current() = start;
        mx::Vector3 out = {};
        mx::transform_vector(&out, &v);
        float lanes[4];
        Reference<game::Float4>::vector(start, v.x, v.y, v.z).store(lanes);
        check_vector(out, lanes, "transform_vector", i);
        if (kScalarIsThisTargetsSemantics) {
            Reference<game::Float4Scalar>::vector(start, v.x, v.y, v.z).store(lanes);
            check_vector(out, lanes, "transform_vector (scalar reference)", i);
        }
    });
}

TEST_CASE("matrix fast path: translate_x/_y/_z, and the scales on Float4, store the per-operation result") {
    using R = Reference<game::Float4>;
    using S = Reference<game::Float4Scalar>;
    for_each_case(0x3003, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        const float a = values.next(), b = values.next(), c = values.next();
        void (*const translations[3])(float) = {mx::translate_x, mx::translate_y, mx::translate_z};
        for (int axis = 0; axis < 3; ++axis) {
            f.current() = start;
            translations[axis](a);
            mx::Matrix want = start;
            R::set(want, 3, game::Float4::splat(a) * R::row(start, axis) + R::row(start, 3));
            check_matrix(f.current(), want, "translate_x/_y/_z", i);
            if (kScalarIsThisTargetsSemantics) {
                mx::Matrix scalar = start;
                S::set(scalar, 3, game::Float4Scalar::splat(a) * S::row(start, axis) + S::row(start, 3));
                check_matrix(f.current(), scalar, "translate_x/_y/_z (scalar reference)", i);
            }
        }

        f.current() = start;
        mx::scale(a, b, c);
        mx::Matrix want = start;
        const float factors[3] = {a, b, c};
        for (int r = 0; r < 3; ++r) R::set(want, r, game::Float4::splat(factors[r]) * R::row(start, r));
        check_matrix(f.current(), want, "scale", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            for (int r = 0; r < 3; ++r) S::set(scalar, r, game::Float4Scalar::splat(factors[r]) * S::row(start, r));
            check_matrix(f.current(), scalar, "scale (scalar reference)", i);
        }

        f.current() = start;
        const mx::Vector3 v = {a, b, c};
        mx::scale_by(&v);
        check_matrix(f.current(), want, "scale_by", i);

        f.current() = start;
        mx::scale_x(a);
        mx::scale_y(b);
        mx::scale_z(c);
        check_matrix(f.current(), want, "scale_x/_y/_z", i);

        f.current() = start;
        mx::scale_uniform(a);
        want = start;
        for (int r = 0; r < 3; ++r) R::set(want, r, game::Float4::splat(a) * R::row(start, r));
        check_matrix(f.current(), want, "scale_uniform", i);
    });
}

TEST_CASE("matrix fast path: transform_points stores the per-operation result for every point") {
    for_each_case(0x4004, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        f.current() = start;
        constexpr int kPoints = 5;
        const xmem::GuestAddr in = MatrixFixture::kSpare, out = MatrixFixture::kSpare + 0x200;
        mx::Vector3 points[kPoints];
        for (int p = 0; p < kPoints; ++p) {
            points[p] = {values.next(), values.next(), values.next()};
            f.write(in + 16 * p, &points[p], sizeof points[p]);
        }
        const mx::PointBatch batch = {out, in, 32, 16};
        mx::transform_points(&batch, kPoints);
        for (int p = 0; p < kPoints; ++p) {
            float want[4];
            Reference<game::Float4>::point(start, points[p].x, points[p].y, points[p].z).store(want);
            check_same_bits(xmem::host<float>(out + 32 * p), want, 4, "transform_points", i);
            if (kScalarIsThisTargetsSemantics) {
                Reference<game::Float4Scalar>::point(start, points[p].x, points[p].y, points[p].z).store(want);
                check_same_bits(xmem::host<float>(out + 32 * p), want, 4, "transform_points (scalar reference)", i);
            }
        }
    });
}

TEST_CASE("matrix fast path: rotate_x, _y, _z and rotate_xyz store the per-operation result") {
    for_each_case(0x5005, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        // Three table entries of (sin, cos) from the same draw, for angles 0x10, 0x20 and 0x30.
        float sin[3], cos[3];
        for (int k = 0; k < 3; ++k) {
            sin[k] = values.next();
            cos[k] = values.next();
            f.set_angle(0x10 * (k + 1), sin[k], cos[k]);
        }
        void (*const rotations[3])(int32_t) = {mx::rotate_x, mx::rotate_y, mx::rotate_z};
        const int planes[3][2] = {{1, 2}, {2, 0}, {0, 1}};   // X: rows 1, 2; Y: rows 2, 0; Z: rows 0, 1
        for (int axis = 0; axis < 3; ++axis) {
            f.current() = start;
            rotations[axis](0x10);
            mx::Matrix want = start;
            Reference<game::Float4>::turn(want, planes[axis][0], planes[axis][1], cos[0], sin[0]);
            check_matrix(f.current(), want, "rotate_x/_y/_z", i);
            if (kScalarIsThisTargetsSemantics) {
                mx::Matrix scalar = start;
                Reference<game::Float4Scalar>::turn(scalar, planes[axis][0], planes[axis][1], cos[0], sin[0]);
                check_matrix(f.current(), scalar, "rotate_x/_y/_z (scalar reference)", i);
            }
        }

        // Z by angles[2] (entry 3), then Y by angles[1] (entry 2), then X by angles[0] (entry 1).
        f.current() = start;
        const int32_t angles[3] = {0x10, 0x20, 0x30};
        mx::rotate_xyz(angles);
        mx::Matrix want = start;
        Reference<game::Float4>::turn(want, 0, 1, cos[2], sin[2]);
        Reference<game::Float4>::turn(want, 2, 0, cos[1], sin[1]);
        Reference<game::Float4>::turn(want, 1, 2, cos[0], sin[0]);
        check_matrix(f.current(), want, "rotate_xyz", i);
    });
}

TEST_CASE("matrix fast path: multiply_left and multiply_right store the per-operation result") {
    for_each_case(0x6006, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();
        const mx::Matrix other = values.matrix();

        f.current() = start;
        mx::multiply_left(&other);
        mx::Matrix want = start;
        Reference<game::Float4>::multiply_left(want, other);
        check_matrix(f.current(), want, "multiply_left", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            Reference<game::Float4Scalar>::multiply_left(scalar, other);
            check_matrix(f.current(), scalar, "multiply_left (scalar reference)", i);
        }

        f.current() = start;
        mx::multiply_right(&other);
        want = start;
        Reference<game::Float4>::multiply_right(want, other);
        check_matrix(f.current(), want, "multiply_right", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            Reference<game::Float4Scalar>::multiply_right(scalar, other);
            check_matrix(f.current(), scalar, "multiply_right (scalar reference)", i);
        }
    });
}

// The products read the other matrix's row i just before they store row i (0x001BADB0). With `left` one row before
// the current matrix, its row 0 is the previous slot's row 3 and its rows 1-3 are the current rows 0-2, each read just
// after the product stored it. A NaN row must be computed again from its coefficients as the stores before it left
// them, which are also the ones its first computation read.
TEST_CASE("matrix fast path: multiply_left reads each overlapping row of its argument after the stores before it") {
    for_each_case(0x7007, [](Values& values, int i) {
        MatrixFixture f;
        const xmem::GuestAddr current = MatrixFixture::kFirst;
        const mx::Matrix previous = values.matrix(), start = values.matrix();
        f.matrix_at(current - 64) = previous;
        f.matrix_at(current) = start;
        mx::multiply_left(xmem::host<mx::Matrix>(current - 16));

        // The reference, in the original's order, over a copy of the same 128 bytes: floats 16-31 are the current
        // matrix, and `left` starts at float 12.
        float bytes[32];
        std::memcpy(bytes, &previous, sizeof previous);
        std::memcpy(bytes + 16, &start, sizeof start);
        using R = Reference<game::Float4>;
        const game::Float4 c0 = game::Float4::load(bytes + 16), c1 = game::Float4::load(bytes + 20),
                           c2 = game::Float4::load(bytes + 24), c3 = game::Float4::load(bytes + 28);
        for (int r = 0; r < 3; ++r) R::combine(bytes + 12 + 4 * r, c0, c1, c2).store(bytes + 16 + 4 * r);
        R::combine4(bytes + 24, c0, c1, c2, c3).store(bytes + 28);
        check_same_bits(&f.matrix_at(current - 64).m[0][0], bytes, 32, "multiply_left, overlapping", i);
    });
}

TEST_CASE("matrix fast path: rotate_axis and rotate_quaternion apply their coefficients as the per-operation path") {
    for_each_case(0x8008, [](Values& values, int i) {
        MatrixFixture f;
        const mx::Matrix start = values.matrix();

        // A quaternion and an axis of the same draw. The coefficients are computed in plain float, as before the fast
        // path; they are read back from the scratch matrix, where both functions leave them.
        const mx::Quaternion q = {values.next(), values.next(), values.next(), values.next()};
        f.current() = start;
        mx::rotate_quaternion(&q);
        const mx::Matrix& s = f.matrix_at(MatrixFixture::kBlock);
        const float qa[3][3] = {{s.m[0][0], s.m[0][1], s.m[0][2]},
                                {s.m[1][0], s.m[1][1], s.m[1][2]},
                                {s.m[2][0], s.m[2][1], s.m[2][2]}};
        mx::Matrix want = start;
        Reference<game::Float4>::apply_3x3(want, qa);
        check_matrix(f.current(), want, "rotate_quaternion", i);
        if (kScalarIsThisTargetsSemantics) {
            mx::Matrix scalar = start;
            Reference<game::Float4Scalar>::apply_3x3(scalar, qa);
            check_matrix(f.current(), scalar, "rotate_quaternion (scalar reference)", i);
        }

        // The axis's coefficients are plain float sums (0x001BAC70's ADDSS and SUBSS, outside the fast path), which this
        // test recomputes; with two NaNs in one of them the compiler's operand order would pick the NaN, so the axis and
        // the angle are ordinary and the specials reach the product through the current matrix.
        f.set_angle(0x10, values.ordinary(), values.ordinary());
        const mx::AxisAngle axis = {values.ordinary(), values.ordinary(), values.ordinary(), 0x10};
        f.current() = start;
        mx::rotate_axis(&axis);
        // a_ij from the scratch matrix's outer product, its row 3 (sin * v) and the cosine kept at 0x00264BD8.
        const float c = f.at<float>(0x00264BD8);
        const float sx = s.m[3][0], sy = s.m[3][1], sz = s.m[3][2];
        const float aa[3][3] = {{s.m[0][0] + c, s.m[0][1] + sz, s.m[0][2] - sy},
                                {s.m[1][0] - sz, s.m[1][1] + c, s.m[1][2] + sx},
                                {s.m[2][0] + sy, s.m[2][1] - sx, s.m[2][2] + c}};
        want = start;
        Reference<game::Float4>::apply_3x3(want, aa);
        check_matrix(f.current(), want, "rotate_axis", i);
    });
}

// Hand-picked lanes where the NaN the per-operation path keeps is not the one plain arithmetic would give on ARM, or
// on a compiler that swapped a commutative operation's operands: each pins one bit pattern.
TEST_CASE("matrix fast path: the recomputed NaNs follow SSE's rule, operand by operand") {
    MatrixFixture f;
    const float inf = from_bits(0x7F800000), nan_a = from_bits(0x7FC0AAAA), nan_b = from_bits(0xFFC0BBBB);
    // translate(0, 1, 1): lane 0 is (0 * inf + 4) + (1 * nan_a + 1 * nan_b), where 0 * inf is invalid (SSE's
    // 0xFFC00000, ARM's 0x7FC00000) and, being the first operand, stays; lane 2 is (0 * 1 + 4) + (nan_a + nan_b), where
    // the sum keeps its first operand's NaN, nan_a.
    f.current() = mx::Matrix{{{inf, 1, 1, 1}, {nan_a, 2, nan_a, 2}, {nan_b, 3, nan_b, 3}, {4, 4, 4, 4}}};
    mx::translate(0, 1, 1);
    CHECK(bits_of(f.current().m[3][0]) == 0xFFC00000u);
    CHECK(f.current().m[3][1] == 9);   // (0 + 4) + (2 + 3)
    CHECK(bits_of(f.current().m[3][2]) == 0x7FC0AAAAu);
    CHECK(f.current().m[3][3] == 9);
    // translate_back_by((inf, 0, 0)): lane 0 is (inf - inf * 1) - 0, invalid; lane 1 is (8 - inf * 1) - 0 = -inf.
    f.current() = mx::Matrix{{{1, 1, 1, 1}, {0, 0, 0, 0}, {0, 0, 0, 0}, {inf, 8, 8, 8}}};
    const mx::Vector3 big = {inf, 0, 0};
    mx::translate_back_by(&big);
    CHECK(bits_of(f.current().m[3][0]) == 0xFFC00000u);
    CHECK(bits_of(f.current().m[3][1]) == 0xFF800000u);
    // rotate_z with cos = inf and sin = 0 over row0 = (0, ...): c * row0 is 0 * inf, invalid, in rows 0 and 1.
    f.set_angle(0x10, 0, inf);
    f.current() = mx::Matrix{{{0, 1, 1, 1}, {1, 0, 1, 1}, {1, 1, 1, 1}, {1, 1, 1, 1}}};
    mx::rotate_z(0x10);
    CHECK(bits_of(f.current().m[0][0]) == 0xFFC00000u);   // inf * 0 + 0 * 1
    CHECK(bits_of(f.current().m[1][1]) == 0xFFC00000u);   // inf * 0 - 0 * 1
    CHECK(f.current().m[0][1] == inf);                      // inf * 1 + 0 * 0
}

// The tests above compare with Float4Unchecked's own NaNs, which on SSE hardware (and in the PC's scalar build) already
// follow SSE's rule except where a compiler swapped a commutative operation's operands: there a function that stored
// an unchecked NaN instead of computing it again would mostly pass. Run with Poisoned instead (matrix/fast_path.h's
// functions are templates on the unchecked type for this), such a function stores kPoison, which no per-operation
// result is, so these tests fail on every target when a recomputation is missing.
namespace {

// A quiet NaN that neither SSE's rule nor any input here gives: SSE's invalid result is 0xFFC00000, and any other NaN
// result is an input NaN's, quietened (bit 22 set); no kSpecials entry quietens to it.
constexpr uint32_t kPoison = 0x7FDEAD00;

bool is_nan_bits(float f) {
    return (bits_of(f) & 0x7FFFFFFFu) > 0x7F800000u;
}

// Float4Unchecked whose arithmetic returns kPoison in every lane that comes out NaN. Loads and stores copy lanes as
// they are, and checked() hands its lanes to Float4 unchanged: only arithmetic results are poisoned, and the functions
// compute again from loaded rows and inputs, never from arithmetic results.
class Poisoned {
  public:
    static Poisoned load(const float* p) { return Poisoned(game::Float4Unchecked::load(p)); }
    void store(float* p) const { v_.store(p); }
    static Poisoned splat(float x) { return Poisoned(game::Float4Unchecked::splat(x)); }
    template <int Lane>
    float lane() const {
        return v_.template lane<Lane>();
    }

    friend Poisoned operator+(const Poisoned& a, const Poisoned& b) { return poisoned(a.v_ + b.v_); }
    friend Poisoned operator-(const Poisoned& a, const Poisoned& b) { return poisoned(a.v_ - b.v_); }
    friend Poisoned operator*(const Poisoned& a, const Poisoned& b) { return poisoned(a.v_ * b.v_); }

    bool has_nan() const { return v_.has_nan(); }
    bool has_nan_xyz() const { return v_.has_nan_xyz(); }
    game::Float4 checked() const { return v_.checked(); }

  private:
    explicit Poisoned(const game::Float4Unchecked& v) : v_(v) {}
    static Poisoned poisoned(const game::Float4Unchecked& v) {
        float lanes[4];
        v.store(lanes);
        for (float& lane : lanes)
            if (is_nan_bits(lane)) std::memcpy(&lane, &kPoison, sizeof lane);
        return Poisoned(game::Float4Unchecked::load(lanes));
    }
    game::Float4Unchecked v_;
};

}  // namespace

TEST_CASE("matrix fast path: the poisoned vector type marks every NaN its arithmetic returns") {
    // The detector itself: an operation's NaN result is kPoison, a number is the operation's own result, and no input
    // this file draws is kPoison or quietens to it.
    const float nan = from_bits(0x7FC12345), inf = from_bits(0x7F800000);
    float lanes[4];
    (Poisoned::splat(nan) * Poisoned::splat(1.0f)).store(lanes);
    CHECK(bits_of(lanes[0]) == kPoison);
    (Poisoned::splat(inf) - Poisoned::splat(inf)).store(lanes);
    CHECK(bits_of(lanes[3]) == kPoison);
    (Poisoned::splat(0.5f) + Poisoned::splat(0.25f)).store(lanes);
    CHECK(lanes[1] == 0.75f);
    for (uint32_t special : kSpecials) CHECK((special | 0x00400000u) != kPoison);
}

TEST_CASE("matrix fast path: every function computes a NaN result again, shown with the poisoned vector type") {
    namespace fp = mx::fast_path;
    using R = Reference<game::Float4>;
    for_each_case(0x9009, [](Values& values, int i) {
        const mx::Matrix start = values.matrix(), other = values.matrix();
        const float x = values.next(), y = values.next(), z = values.next();

        mx::Matrix got = start, want = start;
        fp::translate<Poisoned>(got, x, y, z);
        R::set(want, 3, R::point(start, x, y, z));
        check_matrix(got, want, "translate (poisoned)", i);

        got = start;
        want = start;
        fp::translate_back<Poisoned>(got, x, y, z);
        R::set(want, 3, R::back(start, x, y, z));
        check_matrix(got, want, "translate_back (poisoned)", i);

        mx::Matrix along[3] = {start, start, start};
        fp::translate_along<Poisoned, 0>(along[0], x);
        fp::translate_along<Poisoned, 1>(along[1], x);
        fp::translate_along<Poisoned, 2>(along[2], x);
        for (int axis = 0; axis < 3; ++axis) {
            want = start;
            R::set(want, 3, game::Float4::splat(x) * R::row(start, axis) + R::row(start, 3));
            check_matrix(along[axis], want, "translate_along (poisoned)", i);
        }

        float lanes[4], out4[4];
        mx::Vector3 out = {};
        fp::transform_point<Poisoned>(start, x, y, z, &out);
        R::point(start, x, y, z).store(lanes);
        check_vector(out, lanes, "transform_point (poisoned)", i);
        fp::transform_point4<Poisoned>(start, x, y, z, out4);
        check_same_bits(out4, lanes, 4, "transform_point4 (poisoned)", i);
        fp::transform_vector<Poisoned>(start, x, y, z, &out);
        R::vector(start, x, y, z).store(lanes);
        check_vector(out, lanes, "transform_vector (poisoned)", i);

        // The three rotations in turn, with (cos, sin) drawn from x, y and z.
        got = start;
        fp::turn<Poisoned, 1, 2>(got, x, y);
        fp::turn<Poisoned, 2, 0>(got, y, z);
        fp::turn<Poisoned, 0, 1>(got, z, x);
        want = start;
        R::turn(want, 1, 2, x, y);
        R::turn(want, 2, 0, y, z);
        R::turn(want, 0, 1, z, x);
        check_matrix(got, want, "turn (poisoned)", i);

        // The 3x3 step, with other's rows 0-2 as its coefficients.
        const float a[3][3] = {{other.m[0][0], other.m[0][1], other.m[0][2]},
                               {other.m[1][0], other.m[1][1], other.m[1][2]},
                               {other.m[2][0], other.m[2][1], other.m[2][2]}};
        got = start;
        fp::apply_3x3<Poisoned>(got, a);
        want = start;
        R::apply_3x3(want, a);
        check_matrix(got, want, "apply_3x3 (poisoned)", i);

        got = start;
        fp::multiply_left<Poisoned>(got, &other);
        want = start;
        R::multiply_left(want, other);
        check_matrix(got, want, "multiply_left (poisoned)", i);

        got = start;
        fp::multiply_right<Poisoned>(got, &other);
        want = start;
        R::multiply_right(want, other);
        check_matrix(got, want, "multiply_right (poisoned)", i);
    });
}

// multiply_left with `left` one row before m, as in the overlapping test above: a NaN row computed again must read the
// coefficients the stores before it left there, as its first computation did.
TEST_CASE("matrix fast path: multiply_left computes an overlapping NaN row again from the stored rows (poisoned)") {
    for_each_case(0xA00A, [](Values& values, int i) {
        MatrixFixture f;
        const xmem::GuestAddr current = MatrixFixture::kFirst;
        const mx::Matrix previous = values.matrix(), start = values.matrix();
        f.matrix_at(current - 64) = previous;
        f.matrix_at(current) = start;
        mx::fast_path::multiply_left<Poisoned>(f.matrix_at(current), xmem::host<mx::Matrix>(current - 16));

        float want[32];
        std::memcpy(want, &previous, sizeof previous);
        std::memcpy(want + 16, &start, sizeof start);
        using R = Reference<game::Float4>;
        const game::Float4 c0 = game::Float4::load(want + 16), c1 = game::Float4::load(want + 20),
                           c2 = game::Float4::load(want + 24), c3 = game::Float4::load(want + 28);
        for (int r = 0; r < 3; ++r) R::combine(want + 12 + 4 * r, c0, c1, c2).store(want + 16 + 4 * r);
        R::combine4(want + 24, c0, c1, c2, c3).store(want + 28);
        check_same_bits(&f.matrix_at(current - 64).m[0][0], want, 32, "multiply_left, overlapping (poisoned)", i);
    });
}
