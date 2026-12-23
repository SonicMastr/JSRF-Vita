// MUSASHI/MMath.cpp's assembly functions (0x0014C2B0-0x0014CD80) in C++: the random number generator, vector and
// scalar maths, the angle functions and colour interpolation. Each comment gives the assembly's order of operations,
// which the C++ keeps. Functions that return a float through the scratch cell g_floatResults[0] still store it there.
#include "engine.h"

#include <climits>

#include "MUSASHI/MMatrix.hpp"
#include "MUSASHI/MMath.hpp"

namespace {

// The unit's own .rdata constants (0x001E0E9C and 0x001E0EC4). The decompilation declares them in no header, so
// their values are repeated here.
const float kInverse65536 = 1.5259022e-05f;
const float kDegreesToAngle = 182.04445f;

// CVTSS2SI: rounds to nearest even; NaN and out of range give 0x80000000 (ARM's conversion would saturate).
inline int convert_rounded(float x) {
    if (!(x >= -2147483648.0f && x < 2147483648.0f)) return INT_MIN;
    return engine::round_to_int32_in_range(x);
}

// CVTTSS2SI: truncates; NaN and out of range give 0x80000000.
inline int convert_truncated(float x) {
    if (!(x >= -2147483648.0f && x < 2147483648.0f)) return INT_MIN;
    return (int)x;
}

// FMUL dword [scale]; FISTP dword [g_floatResults]; MOV EAX: radians to the 16-bit angle unit, rounded to nearest
// even. The integer is left in the scratch cell. A NaN angle, or one that rounds outside the int range, stores the
// x87's integer indefinite (0x80000000).
inline int store_angle(double radians, float scale) {
    const double scaled = radians * (double)scale;
    // (-2147483648.5 rounds to even, down to INT_MIN; 2147483647.5 rounds up, out of range)
    const bool in_range = scaled >= -2147483648.5 && scaled < 2147483647.5;
    const int angle = in_range ? engine::round_to_int32_in_range(scaled) : INT_MIN;
    memcpy(&g_floatResults[0], &angle, sizeof angle);
    return angle;
}

// MOVSS [g_floatResults], XMM0; FLD [g_floatResults]: the float result goes through the scratch cell.
inline float through_cell(float value) {
    g_floatResults[0] = value;
    return g_floatResults[0];
}

// The table entry of a 16-bit angle: AND ECX,0xFFFF; SAR ECX,4 (one entry of 8 bytes per 16 units).
inline const MGLSINCOS & entry_of(int angle) {
    return s_lpSinCosTable[(angle & 0xFFFF) >> 4];
}

// IMUL EAX,EAX,0x55; ADD EAX,0x7F on the generator's state.
inline unsigned int step_random() {
    g_dwRandom = g_dwRandom * 0x55u + 0x7Fu;
    return g_dwRandom;
}

}  // namespace

JET2_ENGINE_BEGIN

// 0x0014C2B0. Steps the generator; the result is the state's low 15 bits.
unsigned int __cdecl Random() {
    return step_random() & 0x7FFF;
}

// 0x0014C2D0. Steps the generator, stores the state's low 16 bits as an INTEGER in the scratch cell, then FILD and
// FMUL by 1/65536 (approximately). The original leaves the unrounded product in ST0; this returns it as the declared
// float.
float __cdecl FRandom() {
    const int bits = (int)(step_random() & 0xFFFF);
    memcpy(&g_floatResults[0], &bits, sizeof bits);
    return (float)((double)bits * (double)kInverse65536);
}

// 0x0014C300. out = u + v. All three sums are made before the first store.
void __fastcall vSum(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x + v->x;
    const float y = u->y + v->y;
    const float z = u->z + v->z;
    out->x = x;
    out->y = y;
    out->z = z;
}

// 0x0014C340. u += v.
void __fastcall vAdd(D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x + v->x;
    const float y = u->y + v->y;
    const float z = u->z + v->z;
    u->x = x;
    u->y = y;
    u->z = z;
}

// 0x0014C370. out = v * a.
void __fastcall vProd(D3DVECTOR * out, D3DVECTOR * v, float a) {
    const float x = v->x * a;
    const float y = v->y * a;
    const float z = v->z * a;
    out->x = x;
    out->y = y;
    out->z = z;
}

// 0x0014C3B0. out = u x v: (u.y v.z - v.y u.z, u.z v.x - v.z u.x, u.x v.y - v.x u.y).
void __fastcall vVecProd(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->y * v->z - v->y * u->z;
    const float y = u->z * v->x - v->z * u->x;
    const float z = u->x * v->y - v->x * u->y;
    out->x = x;
    out->y = y;
    out->z = z;
}

// 0x0014C410. out = v times RSQRTSS of (x*x + y*y) + z*z.
void __fastcall vNormalized(D3DVECTOR * out, D3DVECTOR * v) {
    const float x = v->x, y = v->y, z = v->z;
    const float scale = engine::reciprocal_sqrt_estimate(x * x + y * y + z * z);
    out->x = x * scale;
    out->y = y * scale;
    out->z = z * scale;
}

// 0x0014C460. The same, returning the length (SQRTSS). The cell is written before out, and read back after it.
float __fastcall vNormalizedEx(D3DVECTOR * out, D3DVECTOR * v) {
    const float x = v->x, y = v->y, z = v->z;
    const float squared = x * x + y * y + z * z;
    const float length = sqrtf(squared);
    const float scale = engine::reciprocal_sqrt_estimate(squared);
    g_floatResults[0] = length;
    out->x = x * scale;
    out->y = y * scale;
    out->z = z * scale;
    return g_floatResults[0];
}

// 0x0014C4C0. out = u - v.
void __fastcall vDiff(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x - v->x;
    const float y = u->y - v->y;
    const float z = u->z - v->z;
    out->x = x;
    out->y = y;
    out->z = z;
}

// 0x0014C500. u -= v.
void __fastcall vSub(D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x - v->x;
    const float y = u->y - v->y;
    const float z = u->z - v->z;
    u->x = x;
    u->y = y;
    u->z = z;
}

// 0x0014C530. The distance: SQRTSS of (dx*dx + dy*dy) + dz*dz.
float __fastcall vDist(D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x - v->x;
    const float y = u->y - v->y;
    const float z = u->z - v->z;
    return through_cell(sqrtf(x * x + y * y + z * z));
}

// 0x0014C580. The squared distance.
float __fastcall vDistSquared(D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x - v->x;
    const float y = u->y - v->y;
    const float z = u->z - v->z;
    return through_cell(x * x + y * y + z * z);
}

// 0x0014C5C0. out = v times (RSQRTSS of the squared length, times a).
void __fastcall vMultNorm(D3DVECTOR * out, D3DVECTOR * v, float a) {
    const float x = v->x, y = v->y, z = v->z;
    const float scale = engine::reciprocal_sqrt_estimate(x * x + y * y + z * z) * a;
    out->x = x * scale;
    out->y = y * scale;
    out->z = z * scale;
}

// 0x0014C620. The table's sine of a 16-bit angle.
float __fastcall Sin(int x) {
    return entry_of(x).sin;
}

// 0x0014C640. The table's cosine.
float __fastcall Cos(int x) {
    return entry_of(x).cos;
}

// 0x0014C660. The table's sine times RCPSS of its cosine.
float __fastcall Tan(int x) {
    const MGLSINCOS & entry = entry_of(x);
    return through_cell(entry.sin * engine::reciprocal_estimate(entry.cos));
}

// 0x0014C690. CVTSS2SI.
int __cdecl rint(float x) {
    return convert_rounded(x);
}

// 0x0014C6A0. CVTTSS2SI.
int __cdecl tint(float x) {
    return convert_truncated(x);
}

// 0x0014C6B0. The length.
float __fastcall vNorm(D3DVECTOR * v) {
    return through_cell(sqrtf(v->x * v->x + v->y * v->y + v->z * v->z));
}

// 0x0014C6F0. The squared length.
float __fastcall vNormSquared(D3DVECTOR * v) {
    return through_cell(v->x * v->x + v->y * v->y + v->z * v->z);
}

// 0x0014C730. u += v * a: the product is the first operand of each ADDSS.
void __fastcall vAddProd(D3DVECTOR * u, D3DVECTOR * v, float a) {
    const float x = v->x * a + u->x;
    const float y = v->y * a + u->y;
    const float z = v->z * a + u->z;
    u->x = x;
    u->y = y;
    u->z = z;
}

// 0x0014C770. Despite the name this is the arc SINE: FPATAN of (x, sqrt(1 - x*x)), in 16-bit angle units.
// (1 - x*x and FSQRT round at 53 bits, as double does; |x| > 1 gives NaN and so 0x80000000.)
int __cdecl ACos(float x) {
    const double side = sqrt(1.0 - (double)x * (double)x);
    return store_angle(atan2((double)x, side), g_radToU16Angle1);
}

// 0x0014C7A0. Despite the name this is the arc COSINE: the same with FXCH before FPATAN.
int __cdecl ASin(float x) {
    const double side = sqrt(1.0 - (double)x * (double)x);
    return store_angle(atan2(side, (double)x), g_radToU16Angle2);
}

// 0x0014C7D0. FPATAN with x (the first argument) as ST1: atan2(x, y).
int __cdecl ATan(float x, float y) {
    return store_angle(atan2((double)x, (double)y), g_radToU16Angle3);
}

// 0x0014C7F0. FABS.
float __cdecl FAbs(float x) {
    return fabsf(x);
}

// 0x0014C800. The dot product on the x87: (x + y) + z of the three products at 53 bits (each product of two floats
// is exact in a double). The original leaves the unrounded double in ST0; this returns the declared float.
float __fastcall vDot(D3DVECTOR * u, D3DVECTOR * v) {
    const double x = (double)u->x * (double)v->x;
    const double y = (double)u->y * (double)v->y;
    const double z = (double)u->z * (double)v->z;
    return (float)((x + y) + z);
}

// 0x0014C820. SQRTSS.
float __cdecl FSqrt(float x) {
    return through_cell(sqrtf(x));
}

// 0x0014C840. The signed larger (CMP ECX,EDX; CMOVG).
int __fastcall max(int x, int y) {
    return x > y ? x : y;
}

// 0x0014C850. FCOM y against x; C0 (y < x or unordered) takes x, else y.
float __cdecl fmax(float x, float y) {
    return !(y >= x) ? x : y;
}

// 0x0014C870. The same comparison, FCMOVE: C0 clear (y >= x) takes x, else y.
float __cdecl fmin(float x, float y) {
    return y >= x ? x : y;
}

// 0x0014C890. (y - x) * z + x on the x87 at 53 bits.
float __cdecl sub_scale_add(float x, float y, float z) {
    return (float)(((double)y - (double)x) * (double)z + (double)x);
}

// 0x0014C8B0. out = (v - u) * a + u: interpolation from u to v.
void __fastcall vSubScaleAdd(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v, float a) {
    const float x = (v->x - u->x) * a + u->x;
    const float y = (v->y - u->y) * a + u->y;
    const float z = (v->z - u->z) * a + u->z;
    out->x = x;
    out->y = y;
    out->z = z;
}

// 0x0014CB60. The distance in x and z of two vectors.
float __fastcall DistanceXZ(float * u, float * v) {
    const float x = u[0] - v[0];
    const float z = u[2] - v[2];
    return through_cell(sqrtf(x * x + z * z));
}

// 0x0014CBA0. The squared distance in x and z.
float __fastcall DistanceSquaredXZ(D3DVECTOR * u, D3DVECTOR * v) {
    const float x = u->x - v->x;
    const float z = u->z - v->z;
    return through_cell(x * x + z * z);
}

// 0x0014CBD0. Interpolates the three channels of two 0x00RRGGBB colours in place (not shifted): the difference of
// the masked channels, converted to float, times t, rounded back (CVTSS2SI), added to a's channel and masked.
// The alpha byte of the result is zero.
int __fastcall LerpColour(int a, int b, float t) {
    const unsigned int masks[3] = {0x00FF0000u, 0x0000FF00u, 0x000000FFu};
    unsigned int result = 0;
    for (int channel = 0; channel < 3; channel++) {
        const unsigned int from = (unsigned int)a & masks[channel];
        const unsigned int to = (unsigned int)b & masks[channel];
        const int step = convert_rounded((float)(int)(to - from) * t);
        result |= (from + (unsigned int)step) & masks[channel];
    }
    return (int)result;
}

// 0x0014CC60. The third argument limited to at most the first, then to at least the second (signed CMOVG, CMOVL):
// the parameter names do not describe the roles.
int __fastcall clamp(int x, int min, int max) {
    int value = max;
    if (value > x) value = x;
    if (value < min) value = min;
    return value;
}

// 0x0014CC80. The same with unsigned comparisons (CMOVA, CMOVB).
int __fastcall ClampUnsigned(int x, int y, int z) {
    unsigned int value = (unsigned int)z;
    if (value > (unsigned int)x) value = (unsigned int)x;
    if (value < (unsigned int)y) value = (unsigned int)y;
    return (int)value;
}

// 0x0014CCA0. MAXSS x, min then MINSS with max: each gives its second operand when equal or unordered.
float __cdecl FSat(float x, float min, float max) {
    float value = x > min ? x : min;
    value = value < max ? value : max;
    return through_cell(value);
}

// 0x0014CCD0. MULSS by 65536/360, CVTSS2SI.
int __cdecl DegreesToAngle(float degrees) {
    return convert_rounded(degrees * kDegreesToAngle);
}

// 0x0014CCF0. Rotates about Y by a 16-bit angle: x = v.z sin + v.x cos, z = v.z cos - v.x sin, y unchanged. The
// table offset (angle >> 1) & 0x7FF8 is the same entry Sin and Cos read. All reads precede the stores.
void __fastcall RotateVectorY(float * out, float * v, int angle) {
    const MGLSINCOS & entry = entry_of(angle);
    const float x = v[2] * entry.sin + v[0] * entry.cos;
    const float y = v[1];
    const float z = v[2] * entry.cos - v[0] * entry.sin;
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

// 0x0014CD50. out = -v: the sign bit of each word flipped (integer registers, so NaN payloads pass unchanged).
void __fastcall vInverse(D3DVECTOR * out, D3DVECTOR * v) {
    uint32_t words[3];
    memcpy(words, v, sizeof words);
    words[0] ^= 0x80000000u;
    words[1] ^= 0x80000000u;
    words[2] ^= 0x80000000u;
    memcpy(out, words, sizeof words);
}

// 0x0014CD80. SQRTSS of x*x + y*y.
float __cdecl Hypot(float x, float y) {
    return through_cell(sqrtf(x * x + y * y));
}

JET2_ENGINE_END
