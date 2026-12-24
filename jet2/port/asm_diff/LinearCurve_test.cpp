// MUSASHI/LinearCurve.cpp: the assembly against jet2/vita/engine/LinearCurve.cpp.
#include "asm_diff.h"

#include "MUSASHI/CManagerFactory.hpp"

// The definition takes a float pointer; CManagerFactory.hpp declares only another overload.
void __fastcall CopyVector16(float * out, const float * src);
ULONGLONG __cdecl rdtsc();

namespace engine_under_test {
void __fastcall SetCurrentSegment(CurveKeys * keys, int segment);
void __fastcall InterpolateLinear(CurveKeys * keys, float * out, float t);
void __fastcall CopyVector16(float * out, const float * src);
void __fastcall CopyLastKey(float * out, CurveKeys * keys);
void __fastcall SetCubicSegment(CurveKeys * keys, int segment);
void __fastcall InterpolateCubic(CurveKeys * keys, float * out, float t);
ULONGLONG __cdecl rdtsc();
}

// What the rest of the original unit refers to; no trial calls it. (Left undefined, the loader rejects the test.)
int __cdecl tint(float x) { return (int)x; }
ULONG __stdcall CLinearCurve::Release() { return 0; }
ULONG __stdcall CCubicCurve::Release() { return 0; }
HRESULT __stdcall CurveBase::InitKeys(void *, UINT, UINT) { return 0; }
extern "C" LPVOID WINAPI VirtualAlloc(LPVOID, SIZE_T, DWORD, DWORD) { return NULL; }
extern "C" BOOL WINAPI VirtualFree(LPVOID, SIZE_T, DWORD) { return 0; }
extern "C" void WINAPI D3DDevice_SetVerticalBlankCallback(D3DVBLANKCALLBACK) { }
extern "C" const IID IID_IUnknown = {};

using namespace asm_diff;

const int kKeys = 16;            // keys in a table
const int kMaxStrideFloats = 12; // strides of 16, 32 and 48 bytes
const int kPad = 256;            // weight entries before and after the table, for t outside 0..1

// A descriptor with its keys and weights; two equal ones are made, one for each version.
struct Curve {
    CurveKeys keys;
    alignas(16) float data[(kKeys + 2) * kMaxStrideFloats];
    float weights[(256 + 2 * kPad) * 4];
    alignas(16) float out[4];
};

static Curve g_original, g_rewritten;
static int g_slots[4];  // which key each of key0..key3 points at
static int g_specialFloats = 0;

// A float that is now and then a zero, an infinity, a NaN, a denormal or 1.
static float next_value() {
    const uint32_t pick = next_bits() % 64;
    const uint32_t specials[] = {0x00000000, 0x80000000, 0x7F800000, 0xFF800000, 0x7FC01234, 0xFFC05678,
                                 0x00000001, 0x3F800000};
    if (g_specialFloats && pick < 8) {
        float value;
        memcpy(&value, &specials[pick], 4);
        return value;
    }
    return next_float();
}

static void point_keys(Curve & curve) {
    BYTE ** current = &curve.keys.key0;
    curve.keys.first = (BYTE *)curve.data;
    curve.keys.weights = curve.weights + kPad * 4;
    for (int i = 0; i < 4; i++) current[i] = curve.keys.first + g_slots[i] * curve.keys.stride;
}

static void make_curves(int trial) {
    g_specialFloats = trial % 4 == 0;
    for (float & value : g_original.data) value = next_value();
    for (float & value : g_original.weights) value = next_value();
    for (float & value : g_original.out) value = next_value();
    g_original.keys.stride = 16 * (1 + next_bits() % 3);
    g_original.keys.last = 1 + (int)(next_bits() % (kKeys - 1));
    for (int & slot : g_slots) slot = (int)(next_bits() % kKeys);
    g_rewritten = g_original;
    point_keys(g_original);
    point_keys(g_rewritten);
}

// The descriptor's pointers as offsets, so that the two copies compare.
static void expect_same_keys(const char * what, int trial) {
    uint32_t a[8], b[8];
    memcpy(a, &g_original.keys, sizeof(a));
    memcpy(b, &g_rewritten.keys, sizeof(b));
    a[0] -= (uint32_t)&g_original;
    b[0] -= (uint32_t)&g_rewritten;
    a[2] -= (uint32_t)g_original.data;
    b[2] -= (uint32_t)g_rewritten.data;
    for (int i = 4; i < 8; i++) {
        a[i] -= (uint32_t)g_original.data;
        b[i] -= (uint32_t)g_rewritten.data;
    }
    expect_same(what, a, b, sizeof(a), trial);
}

// Every NaN as one NaN. For the two functions that do arithmetic: which operand's payload a NaN result carries
// depends on the order the compiler gives ADDPS and MULPS (NEON has one default NaN anyway). Where a NaN appears
// is still compared.
static void unify_nans(float * values, int count) {
    for (int i = 0; i < count; i++) {
        if (std::isnan(values[i])) values[i] = NAN;
    }
}

static void expect_same_results(const char * what, int trial) {
    for (Curve * curve : {&g_original, &g_rewritten}) {
        unify_nans(curve->out, 4);
        unify_nans(curve->data, sizeof(curve->data) / sizeof(float));
    }
    expect_same(what, g_original.out, g_rewritten.out, sizeof(g_original.out), trial);
    expect_same(what, g_original.data, g_rewritten.data, sizeof(g_original.data), trial);
}

static void expect_same_data(const char * what, int trial) {
    expect_same(what, g_original.out, g_rewritten.out, sizeof(g_original.out), trial);
    expect_same(what, g_original.data, g_rewritten.data, sizeof(g_original.data), trial);
}

// A segment: around both ends of the table, far outside it, or any int.
static int next_segment(int last) {
    const int choices[] = {0, 1, -1, last - 2, last - 1, last, last + 1, INT32_MIN, INT32_MAX};
    const uint32_t pick = next_bits() % 14;
    if (pick < 9) return choices[pick];
    if (pick < 13) return (int)(next_bits() % (kKeys + 4)) - 2;
    return (int)next_bits();
}

static float next_parameter() {
    const uint32_t special[] = {0x00000000, 0x80000000, 0x3F800000, 0x3F7FFFFF, 0x3F800001, 0x00000001, 0x7F800000,
                                0xFF800000, 0x7FC00000, 0x7F7FFFFF, 0x4B7FFFFF, 0xCF000000, 0xBF800000};
    const uint32_t pick = next_bits() % 32;
    if (pick < 13) {
        float value;
        memcpy(&value, &special[pick], 4);
        return value;
    }
    return fabsf(next_float(1.0f));
}

// Where InterpolateLinear and InterpolateCubic write: the separate output, or (aliasing) one of the current keys.
static float * destination(Curve & curve, uint32_t choice) {
    if (choice < 4) return (float *)(&curve.keys.key0)[choice];
    return curve.out;
}

int main() {
    for (int trial = 0; trial < 40000; trial++) {
        make_curves(trial);
        // last may be anything here: these two only compute addresses
        if (trial % 7 == 0) g_original.keys.last = g_rewritten.keys.last = (int)next_bits();
        if (trial % 101 == 0) g_original.keys.last = g_rewritten.keys.last = INT32_MIN;
        if (trial % 103 == 0) g_original.keys.last = g_rewritten.keys.last = 0;
        if (trial % 11 == 0) g_original.keys.stride = g_rewritten.keys.stride = next_bits();

        int segment = next_segment(g_original.keys.last);
        SetCurrentSegment(&g_original.keys, segment);
        engine_under_test::SetCurrentSegment(&g_rewritten.keys, segment);
        expect_same_keys("SetCurrentSegment", trial);

        segment = next_segment(g_original.keys.last);
        SetCubicSegment(&g_original.keys, segment);
        engine_under_test::SetCubicSegment(&g_rewritten.keys, segment);
        expect_same_keys("SetCubicSegment", trial);

        make_curves(trial);
        float t = next_parameter();
        uint32_t choice = next_bits() % 8;
        InterpolateLinear(&g_original.keys, destination(g_original, choice % 2 ? 4 : choice / 2), t);
        engine_under_test::InterpolateLinear(&g_rewritten.keys,
                                             destination(g_rewritten, choice % 2 ? 4 : choice / 2), t);
        expect_same_results("InterpolateLinear", trial);

        make_curves(trial);
        t = next_parameter();
        // t * 255 must stay inside the padded table: NaN and huge values give entry 0
        if (t < -1.0f && t > -1.0e8f) t = -1.0f;
        choice = next_bits() % 8;
        InterpolateCubic(&g_original.keys, destination(g_original, choice), t);
        engine_under_test::InterpolateCubic(&g_rewritten.keys, destination(g_rewritten, choice), t);
        expect_same_results("InterpolateCubic", trial);

        make_curves(trial);
        const int source = (int)(next_bits() % kKeys);
        const int target = next_bits() % 4 == 0 ? source : (int)(next_bits() % kKeys);
        CopyVector16(g_original.data + target * 4, (const float *)(g_original.data + source * 4));
        engine_under_test::CopyVector16(g_rewritten.data + target * 4, (const float *)(g_rewritten.data + source * 4));
        expect_same_data("CopyVector16", trial);

        make_curves(trial);
        if (trial % 13 == 0) g_original.keys.last = g_rewritten.keys.last = 0;
        choice = next_bits() % 8;
        CopyLastKey(destination(g_original, choice), &g_original.keys);
        engine_under_test::CopyLastKey(destination(g_rewritten, choice), &g_rewritten.keys);
        expect_same_data("CopyLastKey", trial);

        // the counter moves between the calls: each reading must lie between its neighbours
        const ULONGLONG before = rdtsc();
        const ULONGLONG rewritten = engine_under_test::rdtsc();
        const ULONGLONG after = rdtsc();
        const int ordered[2] = {before <= rewritten && rewritten <= after, 1};
        const int expected[2] = {1, 1};
        expect_same("rdtsc", expected, ordered, sizeof(expected), trial);
    }
    return finish("LinearCurve");
}
