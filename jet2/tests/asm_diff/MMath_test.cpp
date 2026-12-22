// MUSASHI/MMath.cpp: the assembly against jet2/vita/engine/MMath.cpp.
#include "asm_diff.h"

#include <climits>

#include "MUSASHI/MMatrix.hpp"
#include "MUSASHI/MMath.hpp"

// Declared by no header of the decompilation.
float __fastcall DistanceXZ(float * u, float * v);
float __fastcall DistanceSquaredXZ(D3DVECTOR * u, D3DVECTOR * v);
int __fastcall LerpColour(int a, int b, float t);
int __fastcall ClampUnsigned(int x, int y, int z);
int __cdecl DegreesToAngle(float degrees);
void __fastcall RotateVectorY(float * out, float * v, int angle);
float __cdecl Hypot(float x, float y);

namespace engine_under_test {
unsigned int __cdecl Random();
float __cdecl FRandom();
void __fastcall vSum(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v);
void __fastcall vAdd(D3DVECTOR * u, D3DVECTOR * v);
void __fastcall vProd(D3DVECTOR * out, D3DVECTOR * v, float a);
void __fastcall vVecProd(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v);
void __fastcall vNormalized(D3DVECTOR * out, D3DVECTOR * v);
float __fastcall vNormalizedEx(D3DVECTOR * out, D3DVECTOR * v);
void __fastcall vDiff(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v);
void __fastcall vSub(D3DVECTOR * u, D3DVECTOR * v);
float __fastcall vDist(D3DVECTOR * u, D3DVECTOR * v);
float __fastcall vDistSquared(D3DVECTOR * u, D3DVECTOR * v);
void __fastcall vMultNorm(D3DVECTOR * out, D3DVECTOR * v, float a);
float __fastcall Sin(int x);
float __fastcall Cos(int x);
float __fastcall Tan(int x);
int __cdecl rint(float x);
int __cdecl tint(float x);
float __fastcall vNorm(D3DVECTOR * v);
float __fastcall vNormSquared(D3DVECTOR * v);
void __fastcall vAddProd(D3DVECTOR * u, D3DVECTOR * v, float a);
int __cdecl ACos(float x);
int __cdecl ASin(float x);
int __cdecl ATan(float x, float y);
float __cdecl FAbs(float x);
float __fastcall vDot(D3DVECTOR * u, D3DVECTOR * v);
float __cdecl FSqrt(float x);
#undef max
int __fastcall max(int x, int y);
float __cdecl fmax(float x, float y);
float __cdecl fmin(float x, float y);
float __cdecl sub_scale_add(float x, float y, float z);
void __fastcall vSubScaleAdd(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v, float a);
float __fastcall DistanceXZ(float * u, float * v);
float __fastcall DistanceSquaredXZ(D3DVECTOR * u, D3DVECTOR * v);
int __fastcall LerpColour(int a, int b, float t);
int __fastcall clamp(int x, int min, int max);
int __fastcall ClampUnsigned(int x, int y, int z);
float __cdecl FSat(float x, float min, float max);
int __cdecl DegreesToAngle(float degrees);
void __fastcall RotateVectorY(float * out, float * v, int angle);
void __fastcall vInverse(D3DVECTOR * out, D3DVECTOR * v);
float __cdecl Hypot(float x, float y);
}

unsigned int g_dwRandom = 1;   // CollisionPlane.cpp's generator state, which this unit is tested without

// The table's set-up and tear-down in the original call these; no test reaches them, but the program must link them.
extern "C" LPVOID WINAPI VirtualAlloc(LPVOID, SIZE_T, DWORD, DWORD) { return 0; }
extern "C" BOOL WINAPI VirtualFree(LPVOID, SIZE_T, DWORD) { return 0; }

using namespace asm_diff;

namespace {

MGLSINCOS s_table[4096];

float from_bits(uint32_t bits) {
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

// Mostly ordinary numbers; one in four is an edge value (zeros, ones, infinities, a NaN, huge, tiny, ties for the
// rounding conversions) or any bit pattern at all.
float sample() {
    static const uint32_t edges[] = {
        0x00000000u, 0x80000000u, 0x3F800000u, 0xBF800000u, 0x7F800000u, 0xFF800000u, 0x7FC00000u, 0x7F7FFFFFu,
        0x00000001u, 0x3F000000u, 0x40200000u, 0xC0200000u, 0x4F000000u, 0xCF000000u, 0x4EFFFFFFu, 0x3F7FFFFFu,
        0x3F800001u, 0x501502F9u,
    };
    const uint32_t kind = next_bits() % 16;
    if (kind == 0) return from_bits(edges[next_bits() % (sizeof edges / 4)]);
    if (kind == 1) return from_bits(next_bits());
    if (kind == 2) return (float)((int)(next_bits() % 9) - 4) * 0.5f;
    if (kind == 3) return next_float(1.0f);
    return next_float();
}

// Twelve floats: three vectors and a spare.
struct Block {
    float values[12];
    D3DVECTOR * vector(int index) { return (D3DVECTOR *)&values[index * 3]; }
};

Block random_block() {
    Block block;
    // half of the blocks hold only ordinary values, so that rounding order is exercised without NaNs
    const bool ordinary = (next_bits() & 1) != 0;
    for (int i = 0; i < 12; i++) block.values[i] = ordinary ? next_float() : sample();
    return block;
}

// The arithmetic functions can meet two NaNs in one operation (an input NaN and the NaN of inf - inf, say). Which of
// the two payloads survives depends on the operand order of ADD and MUL, which C++ does not fix (and x87 and ARM
// choose differently again), so for those functions any NaN equals any NaN. Everything else must match to the bit.
void unify_nans(float * values, int count) {
    for (int i = 0; i < count; i++) {
        uint32_t bits;
        memcpy(&bits, &values[i], 4);
        if ((bits & 0x7FFFFFFFu) > 0x7F800000u) values[i] = from_bits(0x7FC00000u);
    }
}

void reset_cells() {
    for (int i = 0; i < 8; i++) g_floatResults[i] = 1234.5f + i;
}

// Runs the two calls on their own copies of the block, with the scratch cells reset before each, and compares the
// copies and the cells.
template <class Original, class Rewritten>
void compare_block(const char * what, const Block & input, int trial, Original original, Rewritten rewritten,
                   bool arithmetic = true) {
    Block a = input, b = input;
    float cells_a[8], cells_b[8];
    reset_cells();
    original(a);
    memcpy(cells_a, g_floatResults, sizeof cells_a);
    reset_cells();
    rewritten(b);
    memcpy(cells_b, g_floatResults, sizeof cells_b);
    if (arithmetic) {
        unify_nans(a.values, 12);
        unify_nans(b.values, 12);
        unify_nans(cells_a, 8);
        unify_nans(cells_b, 8);
    }
    expect_same(what, a.values, b.values, sizeof a.values, trial);
    expect_same(what, cells_a, cells_b, sizeof cells_a, trial);
}

// The same for a function that returns a value of four bytes.
template <class Original, class Rewritten>
void compare_value(const char * what, int trial, Original original, Rewritten rewritten) {
    float cells_a[8], cells_b[8];
    reset_cells();
    const auto a = original();
    memcpy(cells_a, g_floatResults, sizeof cells_a);
    reset_cells();
    const auto b = rewritten();
    memcpy(cells_b, g_floatResults, sizeof cells_b);
    expect_same(what, &a, &b, 4, trial);
    expect_same(what, cells_a, cells_b, sizeof cells_a, trial);
}

// The same for a float result of several arithmetic operations.
template <class Original, class Rewritten>
void compare_arithmetic(const char * what, int trial, Original original, Rewritten rewritten) {
    float a[9], b[9];   // the result, then the scratch cells
    reset_cells();
    a[0] = original();
    memcpy(&a[1], g_floatResults, 8 * sizeof(float));
    reset_cells();
    b[0] = rewritten();
    memcpy(&b[1], g_floatResults, 8 * sizeof(float));
    unify_nans(a, 9);
    unify_nans(b, 9);
    expect_same(what, a, b, sizeof a, trial);
}

#define ARITHMETIC(name, call_original, call_rewritten) \
    compare_arithmetic(name, trial, [&] { return call_original; }, [&] { return call_rewritten; })
#define BLOCK(name, call_original, call_rewritten) \
    compare_block(name, in, trial, [&](Block & m) { call_original; }, [&](Block & m) { call_rewritten; })
#define VALUE(name, call_original, call_rewritten) \
    compare_value(name, trial, [&] { return call_original; }, [&] { return call_rewritten; })
namespace e = engine_under_test;

void test_random(int trial) {
    const uint32_t seed = next_bits();
    g_dwRandom = seed;
    const unsigned int a = Random();
    const unsigned int state_a = g_dwRandom;
    g_dwRandom = seed;
    const unsigned int b = e::Random();
    expect_same("Random", &a, &b, 4, trial);
    expect_same("Random state", &state_a, &g_dwRandom, 4, trial);

    g_dwRandom = seed;
    reset_cells();
    const float fa = FRandom();
    float cell_a = g_floatResults[0];
    const unsigned int fstate_a = g_dwRandom;
    g_dwRandom = seed;
    reset_cells();
    const float fb = e::FRandom();
    expect_same("FRandom", &fa, &fb, 4, trial);
    expect_same("FRandom cell", &cell_a, &g_floatResults[0], 4, trial);
    expect_same("FRandom state", &fstate_a, &g_dwRandom, 4, trial);
}

// The vector functions. BLOCK(m) gives each side its own copy m of the inputs; vectors 0 to 2 are used in the
// out-of-place and aliasing forms.
void test_vectors(int trial) {
    const Block in = random_block();
    const float s = sample();

    BLOCK("vSum", vSum(m.vector(3), m.vector(0), m.vector(1)), e::vSum(m.vector(3), m.vector(0), m.vector(1)));
    BLOCK("vSum out=u", vSum(m.vector(0), m.vector(0), m.vector(1)), e::vSum(m.vector(0), m.vector(0), m.vector(1)));
    BLOCK("vSum out=v", vSum(m.vector(1), m.vector(0), m.vector(1)), e::vSum(m.vector(1), m.vector(0), m.vector(1)));
    BLOCK("vAdd", vAdd(m.vector(0), m.vector(1)), e::vAdd(m.vector(0), m.vector(1)));
    BLOCK("vAdd u=v", vAdd(m.vector(0), m.vector(0)), e::vAdd(m.vector(0), m.vector(0)));
    BLOCK("vProd", vProd(m.vector(3), m.vector(0), s), e::vProd(m.vector(3), m.vector(0), s));
    BLOCK("vProd out=v", vProd(m.vector(0), m.vector(0), s), e::vProd(m.vector(0), m.vector(0), s));
    BLOCK("vVecProd", vVecProd(m.vector(3), m.vector(0), m.vector(1)),
          e::vVecProd(m.vector(3), m.vector(0), m.vector(1)));
    BLOCK("vVecProd out=u", vVecProd(m.vector(0), m.vector(0), m.vector(1)),
          e::vVecProd(m.vector(0), m.vector(0), m.vector(1)));
    BLOCK("vVecProd out=v", vVecProd(m.vector(1), m.vector(0), m.vector(1)),
          e::vVecProd(m.vector(1), m.vector(0), m.vector(1)));
    BLOCK("vNormalized", vNormalized(m.vector(3), m.vector(0)), e::vNormalized(m.vector(3), m.vector(0)));
    BLOCK("vNormalized out=v", vNormalized(m.vector(0), m.vector(0)), e::vNormalized(m.vector(0), m.vector(0)));
    BLOCK("vDiff", vDiff(m.vector(3), m.vector(0), m.vector(1)), e::vDiff(m.vector(3), m.vector(0), m.vector(1)));
    BLOCK("vDiff out=v", vDiff(m.vector(1), m.vector(0), m.vector(1)),
          e::vDiff(m.vector(1), m.vector(0), m.vector(1)));
    BLOCK("vSub", vSub(m.vector(0), m.vector(1)), e::vSub(m.vector(0), m.vector(1)));
    BLOCK("vSub u=v", vSub(m.vector(0), m.vector(0)), e::vSub(m.vector(0), m.vector(0)));
    BLOCK("vMultNorm", vMultNorm(m.vector(3), m.vector(0), s), e::vMultNorm(m.vector(3), m.vector(0), s));
    BLOCK("vMultNorm out=v", vMultNorm(m.vector(0), m.vector(0), s), e::vMultNorm(m.vector(0), m.vector(0), s));
    BLOCK("vAddProd", vAddProd(m.vector(0), m.vector(1), s), e::vAddProd(m.vector(0), m.vector(1), s));
    BLOCK("vAddProd u=v", vAddProd(m.vector(0), m.vector(0), s), e::vAddProd(m.vector(0), m.vector(0), s));
    BLOCK("vSubScaleAdd", vSubScaleAdd(m.vector(3), m.vector(0), m.vector(1), s),
          e::vSubScaleAdd(m.vector(3), m.vector(0), m.vector(1), s));
    BLOCK("vSubScaleAdd out=u", vSubScaleAdd(m.vector(0), m.vector(0), m.vector(1), s),
          e::vSubScaleAdd(m.vector(0), m.vector(0), m.vector(1), s));
    BLOCK("vSubScaleAdd out=v", vSubScaleAdd(m.vector(1), m.vector(0), m.vector(1), s),
          e::vSubScaleAdd(m.vector(1), m.vector(0), m.vector(1), s));
    compare_block("vInverse", in, trial, [&](Block & m) { vInverse(m.vector(3), m.vector(0)); },
                  [&](Block & m) { e::vInverse(m.vector(3), m.vector(0)); }, false);
    compare_block("vInverse out=v", in, trial, [&](Block & m) { vInverse(m.vector(0), m.vector(0)); },
                  [&](Block & m) { e::vInverse(m.vector(0), m.vector(0)); }, false);

    // vNormalizedEx: an ordinary output, the output over the input, and the output over the scratch cells (the length
    // is stored before the vector and read back after it)
    Block a = in, b = in;
    reset_cells();
    float ra = vNormalizedEx(a.vector(3), a.vector(0));
    float cell_a = g_floatResults[0];
    reset_cells();
    float rb = e::vNormalizedEx(b.vector(3), b.vector(0));
    expect_same("vNormalizedEx", &ra, &rb, 4, trial);
    expect_same("vNormalizedEx cell", &cell_a, &g_floatResults[0], 4, trial);
    expect_same("vNormalizedEx out", a.values, b.values, sizeof a.values, trial);
    ra = vNormalizedEx(a.vector(0), a.vector(0));
    rb = e::vNormalizedEx(b.vector(0), b.vector(0));
    expect_same("vNormalizedEx out=v", &ra, &rb, 4, trial);
    expect_same("vNormalizedEx out=v out", a.values, b.values, sizeof a.values, trial);
    BLOCK("vNormalizedEx out=cells", (m.values[11] = vNormalizedEx((D3DVECTOR *)g_floatResults, m.vector(0))),
          (m.values[11] = e::vNormalizedEx((D3DVECTOR *)g_floatResults, m.vector(0))));
}

void test_measures(int trial) {
    Block m = random_block();
    D3DVECTOR * u = m.vector(0);
    D3DVECTOR * v = m.vector(1);
    ARITHMETIC("vDist", vDist(u, v), e::vDist(u, v));
    ARITHMETIC("vDist u=v", vDist(u, u), e::vDist(u, u));
    ARITHMETIC("vDistSquared", vDistSquared(u, v), e::vDistSquared(u, v));
    ARITHMETIC("vNorm", vNorm(u), e::vNorm(u));
    ARITHMETIC("vNormSquared", vNormSquared(u), e::vNormSquared(u));
    ARITHMETIC("vDot", vDot(u, v), e::vDot(u, v));
    ARITHMETIC("vDot u=v", vDot(u, u), e::vDot(u, u));
    ARITHMETIC("DistanceXZ", DistanceXZ(&m.values[0], &m.values[3]), e::DistanceXZ(&m.values[0], &m.values[3]));
    ARITHMETIC("DistanceSquaredXZ", DistanceSquaredXZ(u, v), e::DistanceSquaredXZ(u, v));
}

void test_angle_table(int angle, int trial) {
    VALUE("Sin", Sin(angle), e::Sin(angle));
    VALUE("Cos", Cos(angle), e::Cos(angle));
    ARITHMETIC("Tan", Tan(angle), e::Tan(angle));
    Block in = random_block();
    BLOCK("RotateVectorY", RotateVectorY(&m.values[9], &m.values[0], angle),
          e::RotateVectorY(&m.values[9], &m.values[0], angle));
    BLOCK("RotateVectorY out=v", RotateVectorY(&m.values[0], &m.values[0], angle),
          e::RotateVectorY(&m.values[0], &m.values[0], angle));
}

// FPATAN is an x87 transcendental; the angle is rounded to an integer, so the results are compared exactly and a
// difference of one unit would show.
void test_angles(float x, float y, int trial) {
    VALUE("ACos", ACos(x), e::ACos(x));
    VALUE("ASin", ASin(x), e::ASin(x));
    VALUE("ATan", ATan(x, y), e::ATan(x, y));
}

void test_scalars(int trial) {
    const float x = sample(), y = sample(), z = sample();
    VALUE("rint", rint(x), e::rint(x));
    VALUE("tint", tint(x), e::tint(x));
    VALUE("DegreesToAngle", DegreesToAngle(x), e::DegreesToAngle(x));
    VALUE("FAbs", FAbs(x), e::FAbs(x));
    VALUE("FSqrt", FSqrt(x), e::FSqrt(x));
    VALUE("fmax", fmax(x, y), e::fmax(x, y));
    VALUE("fmin", fmin(x, y), e::fmin(x, y));
    VALUE("fmax equal", fmax(x, x), e::fmax(x, x));
    VALUE("fmin equal", fmin(x, x), e::fmin(x, x));
    ARITHMETIC("sub_scale_add", sub_scale_add(x, y, z), e::sub_scale_add(x, y, z));
    ARITHMETIC("Hypot", Hypot(x, y), e::Hypot(x, y));
    VALUE("FSat", FSat(x, y, z), e::FSat(x, y, z));
    VALUE("FSat at min", FSat(x, x, z), e::FSat(x, x, z));
    VALUE("FSat at max", FSat(x, y, x), e::FSat(x, y, x));

    // half small (ties and equal arguments), half any integers
    const bool small = (next_bits() & 1) != 0;
    const int i = small ? (int)(next_bits() % 7) - 3 : (int)next_bits();
    const int j = small ? (int)(next_bits() % 7) - 3 : (int)next_bits();
    const int k = small ? (int)(next_bits() % 7) - 3 : (int)next_bits();
    VALUE("max", max(i, j), e::max(i, j));
    VALUE("clamp", clamp(i, j, k), e::clamp(i, j, k));
    VALUE("ClampUnsigned", ClampUnsigned(i, j, k), e::ClampUnsigned(i, j, k));

    const int from = (int)next_bits(), to = (int)next_bits();
    const float t = (next_bits() & 1) != 0 ? next_float(2.0f) : sample();
    VALUE("LerpColour", LerpColour(from, to, t), e::LerpColour(from, to, t));
    VALUE("LerpColour same", LerpColour(from, from, t), e::LerpColour(from, from, t));
}

}  // namespace

int main() {
    unsigned short cw = 0x027F;   // the x87 at 53 bits, as the game runs it
    __asm__("fldcw %0" : : "m"(cw));

    for (int i = 0; i < 4096; i++) {
        s_table[i].sin = i % 16 == 0 ? (float)((int)(next_bits() % 3) - 1) : next_float(1.0f);
        s_table[i].cos = i % 16 == 1 ? (float)((int)(next_bits() % 3) - 1) : next_float(1.0f);
    }
    s_lpSinCosTable = s_table;

    for (int trial = 0; trial < 20000; trial++) {
        test_random(trial);
        test_vectors(trial);
        test_measures(trial);
        test_scalars(trial);
        test_angle_table((int)next_bits(), trial);
    }
    // every 16-bit angle
    for (int angle = 0; angle < 0x10000; angle++) test_angle_table(angle, angle);
    for (int trial = 0; trial < 200000; trial++) {
        test_angles(next_float(1.0f), next_float(1.0f), trial);
        test_angles(sample(), sample(), trial);
    }
    // the arc functions near the ends of their range, and ATan on the axes and diagonals
    for (uint32_t step = 0; step < 4096; step++) {
        test_angles(from_bits(0x3F800000u - step), 0.0f, (int)step);
        test_angles(from_bits(0xBF800000u - step), -0.0f, (int)step);
        const float value = (float)((int)step - 2048) / 64.0f;
        test_angles(value, value, (int)step);
        test_angles(value, -value, (int)step);
        test_angles(0.0f, value, (int)step);
        test_angles(value, 0.0f, (int)step);
    }
    return finish("MMath");
}
