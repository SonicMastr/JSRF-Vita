// The math library's vector functions (spec M10 §4, Task 4). The original computes each component with scalar SSE
// (MOVSS, ADDSS, MULSS) in the order each comment gives; every function reads all its inputs before it stores an
// output, so an output may be one of the inputs.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "game/float4.h"
#include "game/global.h"
#include "math/math.h"

namespace game::math {
namespace {

bool is_nan(float f) {
    return detail::float_is_nan_bits(detail::float_bits(f));
}

// (x*x + y*y) + z*z, as the original sums its squares. The fast path of spec M18-D8 (float4.h): the plain float sum,
// tested for NaN once; only a NaN sums again with SSE's NaN rule after each operation (M15-D13), which then decides
// its bits. A result that is not NaN had no NaN on its way, so the rule changed nothing.
float squared_length(float x, float y, float z) {
    const float fast = (x * x + y * y) + z * z;
    if (!is_nan(fast)) return fast;
    return sse_add(sse_add(sse_multiply(x, x), sse_multiply(y, y)), sse_multiply(z, z));
}

// (v.x * r, v.y * r, v.z * r), MULSS each, the same way: plain products, and SSE's rule for them when one is NaN. A
// zero vector's normalization reaches 0 * infinity here, where ARM's raw multiply gives a positive NaN instead of SSE's
// indefinite (M15-D13).
Vector3 scaled(const Vector3& v, float r) {
    const Vector3 fast = {v.x * r, v.y * r, v.z * r};
    if (!(int(is_nan(fast.x)) | int(is_nan(fast.y)) | int(is_nan(fast.z)))) return fast;
    return {sse_multiply(v.x, r), sse_multiply(v.y, r), sse_multiply(v.z, r)};
}

// Stores `value` in the result dword and returns it, as the original does (MOVSS [0x00264BB4]; FLD [0x00264BB4]).
float return_result(float value) {
    global<float>(kResult) = value;
    return value;
}

}  // namespace

void add(Vector3* out, const Vector3* a, const Vector3* b) {
    const Vector3 r = {a->x + b->x, a->y + b->y, a->z + b->z};
    *out = r;
}

void add_in_place(Vector3* a, const Vector3* b) {
    add(a, a, b);
}

void scale(Vector3* out, const Vector3* v, float s) {
    const Vector3 r = {v->x * s, v->y * s, v->z * s};
    *out = r;
}

// a.y*b.z - b.y*a.z, a.z*b.x - b.z*a.x, a.x*b.y - b.x*a.y (0x0014C3D0-0x0014C3F4).
void cross(Vector3* out, const Vector3* a, const Vector3* b) {
    const Vector3 r = {a->y * b->z - b->y * a->z, a->z * b->x - b->z * a->x, a->x * b->y - b->x * a->y};
    *out = r;
}

// v times the estimate of 1/|v| (RSQRTSS, spec M10-D1).
// The estimate is computed once, from the exact squared length, so both of scaled()'s paths multiply by the same r.
void normalize(Vector3* out, const Vector3* v) {
    const float r = rsqrt_estimate(squared_length(v->x, v->y, v->z));
    // 0x0014C442-0x0014C44A are MULSS.
    const Vector3 n = scaled(*v, r);
    *out = n;
}

// The same, and SQRTSS of the squared length, stored in the result dword and returned.
float normalize_and_length(Vector3* out, const Vector3* v) {
    const float squared = squared_length(v->x, v->y, v->z);
    const float len = sse_sqrt(squared);
    const float r = rsqrt_estimate(squared);
    global<float>(kResult) = len;
    const Vector3 n = scaled(*v, r);
    *out = n;
    return len;
}

void subtract(Vector3* out, const Vector3* a, const Vector3* b) {
    const Vector3 r = {a->x - b->x, a->y - b->y, a->z - b->z};
    *out = r;
}

void subtract_in_place(Vector3* a, const Vector3* b) {
    subtract(a, a, b);
}

float distance(const Vector3* a, const Vector3* b) {
    return return_result(std::sqrt(squared_length(a->x - b->x, a->y - b->y, a->z - b->z)));
}

float distance_squared(const Vector3* a, const Vector3* b) {
    return return_result(squared_length(a->x - b->x, a->y - b->y, a->z - b->z));
}

// v times (the estimate of 1/|v|) * length: the estimate is scaled first (0x0014C5F8), then each component.
void normalize_to(Vector3* out, const Vector3* v, float length) {
    const float r = sse_multiply(rsqrt_estimate(squared_length(v->x, v->y, v->z)), length);
    const Vector3 n = scaled(*v, r);
    *out = n;
}

float length(const Vector3* v) {
    return return_result(std::sqrt(squared_length(v->x, v->y, v->z)));
}

float length_squared(const Vector3* v) {
    return return_result(squared_length(v->x, v->y, v->z));
}

// v * s + a per component (MULSS, then ADDSS of a).
void add_scaled_in_place(Vector3* a, const Vector3* v, float s) {
    const Vector3 r = {v->x * s + a->x, v->y * s + a->y, v->z * s + a->z};
    *a = r;
}

// The x87 dot product (0x0014C800): each product is exact in the x87's 53-bit precision (two floats' product fits),
// the sums round to 53 bits, (x + y) first, and the result is returned unrounded in ST0: a double (spec M10-D6).
double dot(const Vector3* a, const Vector3* b) {
    const double xx = double(a->x) * double(b->x);
    const double yy = double(a->y) * double(b->y);
    const double zz = double(a->z) * double(b->z);
    return (xx + yy) + zz;
}

// (b - a) * t + a per component.
void lerp(Vector3* out, const Vector3* a, const Vector3* b, float t) {
    // MOVSS at 0x0014C8BA-0x0014C903 permits packed inputs and outputs. The title
    // passes a vector at 0x075D6C2A on Vita (M15 device-validation note); a typed
    // float load would require four-byte alignment there. Copy before arithmetic
    // so packed vectors and an output overlapping either input both work.
    Vector3 from, to;
    std::memcpy(&from, a, sizeof from);
    std::memcpy(&to, b, sizeof to);
    const Vector3 r = {(to.x - from.x) * t + from.x, (to.y - from.y) * t + from.y,
                       (to.z - from.z) * t + from.z};
    std::memcpy(out, &r, sizeof r);
}

// In the horizontal plane: (ax - bx)^2 + (az - bz)^2, y ignored.
float horizontal_distance(const Vector3* a, const Vector3* b) {
    const float dx = a->x - b->x, dz = a->z - b->z;
    return return_result(std::sqrt(dx * dx + dz * dz));
}

float horizontal_distance_squared(const Vector3* a, const Vector3* b) {
    const float dx = a->x - b->x, dz = a->z - b->z;
    return return_result(dx * dx + dz * dz);
}

// About Y by a binary angle, from the angle table: (z*sin + x*cos, y, z*cos - x*sin). The entry is
// (angle >> 1) & 0x7FF8 bytes in (as MMATRIX's rotations index it; the unsigned shift agrees under the mask).
void rotate_y(Vector3* out, const Vector3* v, int32_t angle) {
    const xmem::GuestAddr entry = global<xmem::GuestAddr>(kAngleTable) + ((uint32_t(angle) >> 1) & 0x7FF8);
    const float sin = *xmem::host<float>(entry), cos = *xmem::host<float>(entry + 4);
    const Vector3 r = {v->z * sin + v->x * cos, v->y, v->z * cos - v->x * sin};
    *out = r;
}

// XOR of each component's sign bit (integer moves), so a NaN or a zero keeps its payload and flips its sign.
void negate(Vector3* out, const Vector3* v) {
    uint32_t bits[3];
    std::memcpy(bits, v, sizeof bits);
    for (uint32_t& b : bits) b ^= 0x80000000u;
    std::memcpy(out, bits, sizeof bits);
}

}  // namespace game::math
