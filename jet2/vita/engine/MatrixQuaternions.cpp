// MUSASHI/MatrixQuaternions.asm (0x001BB7C0-0x001BB9A0) in C++: the matrix stack's quaternion rotation and its
// one-axis scales. A matrix is four rows of four floats; *g_lplpCurrentMatrix is the top of the stack.
#include "engine.h"

#include "MUSASHI/MMatrix.hpp"

// MMatrix.cpp's globals that no header declares.
extern float * * g_lplpCurrentMatrix;
extern float * g_lpMatrixStackBase;

JET2_ENGINE_BEGIN

namespace {

// One row of a matrix in a vector register, lane by lane (MULPS, ADDPS; VMUL, VADD, never VMLA).
#if defined(__i386__) || defined(__x86_64__)
typedef __m128 Row;
inline Row load_row(const float * p) { return _mm_loadu_ps(p); }
inline void store_row(float * p, Row row) { _mm_storeu_ps(p, row); }
inline Row splat(float value) { return _mm_set1_ps(value); }
inline Row mul(Row a, Row b) { return _mm_mul_ps(a, b); }
inline Row add(Row a, Row b) { return _mm_add_ps(a, b); }
#else
typedef float32x4_t Row;
inline Row load_row(const float * p) { return vld1q_f32(p); }
inline void store_row(float * p, Row row) { vst1q_f32(p, row); }
inline Row splat(float value) { return vdupq_n_f32(value); }
inline Row mul(Row a, Row b) { return vmulq_f32(a, b); }
inline Row add(Row a, Row b) { return vaddq_f32(a, b); }
#endif

// x * row0 + y * row1 + z * row2, summed left to right.
inline Row combine3(float x, Row row0, float y, Row row1, float z, Row row2) {
    return add(add(mul(splat(x), row0), mul(splat(y), row1)), mul(splat(z), row2));
}

// row[axis] *= a.
inline void scale_row(int axis, float a) {
    float * row = *g_lplpCurrentMatrix + 4 * axis;
    store_row(row, mul(splat(a), load_row(row)));
}

}  // namespace

// 0x001BB7C0. Builds the rotation matrix of q in the first three rows and columns of the matrix at the bottom of the
// stack (its other elements are left alone), then current = rotation * current for rows 0 to 2. The diagonal is
// written before q is read the second time.
void __fastcall Quaternion(MGLQUATERNION * q) {
    float * m = *g_lplpCurrentMatrix;
    float * rotation = g_lpMatrixStackBase;

    float xx = q->x * q->x;
    float yy = q->y * q->y;
    float zz = q->z * q->z;
    xx += xx;
    yy += yy;
    zz += zz;
    rotation[0] = (1.0f - yy) - zz;
    rotation[5] = (1.0f - zz) - xx;
    rotation[10] = (1.0f - xx) - yy;

    const float w = q->w;
    const float x = q->x;
    const float y = q->y;
    const float z = q->z;

    float product = x * y;
    float with_w = z * w;
    product += product;
    with_w += with_w;
    rotation[1] = product - with_w;
    rotation[4] = product + with_w;

    product = z * x;
    with_w = y * w;
    product += product;
    with_w += with_w;
    rotation[8] = product - with_w;
    rotation[2] = product + with_w;

    product = y * z;
    with_w = x * w;
    product += product;
    with_w += with_w;
    rotation[6] = product - with_w;
    rotation[9] = product + with_w;

    const Row row0 = load_row(m);
    const Row row1 = load_row(m + 4);
    const Row row2 = load_row(m + 8);
    const Row out0 = combine3(rotation[0], row0, rotation[1], row1, rotation[2], row2);
    const Row out1 = combine3(rotation[4], row0, rotation[5], row1, rotation[6], row2);
    const Row out2 = combine3(rotation[8], row0, rotation[9], row1, rotation[10], row2);
    store_row(m, out0);
    store_row(m + 4, out1);
    store_row(m + 8, out2);
}

// 0x001BB960. Row 0 times a.
void ScaleX(float a) {
    scale_row(0, a);
}

// 0x001BB980. Row 1 times a.
void ScaleY(float a) {
    scale_row(1, a);
}

// 0x001BB9A0. Row 2 times a.
void ScaleZ(float a) {
    scale_row(2, a);
}

JET2_ENGINE_END
