// MUSASHI/CollisionPlane.cpp: the assembly against jet2/vita/engine/CollisionPlane.cpp.
//
// Every case runs on one arena of floats: the original writes into it, the arena is put back, the C++ writes into it
// at the same addresses, and the whole arena, the return value and g_scratchFloat are compared. So aliased calls,
// writes past an output and the pointers MakeTriangle stores are all checked.
#include "asm_diff.h"

#include "MUSASHI/CollisionPlane.hpp"

BOOL __fastcall SpheresOverlap(float * out, float * sphereA, float * sphereB);
BOOL __fastcall IsInTriangleYZ(float * triangle, float * point);
BOOL __fastcall IsInTriangleXZ(float * triangle, float * point);
BOOL __fastcall IsInTriangleXY(float * triangle, float * point);

extern DWORD g_absMaskData;
extern float g_toleranceData;
extern float g_oneData;
extern DWORD g_absMaskData2_MAYBE;
extern float g_scratchFloat;

namespace engine_under_test {
BOOL __fastcall SpheresOverlap(float * out, float * sphereA, float * sphereB);
BOOL __fastcall IsPointBetween(float * segment, float * point);
float __fastcall DistanceToLine(float * out, float * point, float * line);
void __cdecl MakeSegment(float * out, float * start, float * end);
BOOL __fastcall IsInTriangleYZ(float * triangle, float * point);
BOOL __fastcall IsInTriangleXZ(float * triangle, float * point);
BOOL __fastcall IsInTriangleXY(float * triangle, float * point);
BOOL __fastcall IsInTriangle(float * triangle, float * point);
float __fastcall DistanceToPlane(float * out, float * point, float * plane);
void __cdecl MakePlane(float * out, float * vertexA, float * vertexB, float * vertexC);
void __cdecl MakeTriangle(float * plane, float * cornerA, float * cornerB, float * cornerC);
float __cdecl DistanceBetweenLines(float * outPointA, float * outPointB, float * lineA, float * lineB);
BOOL __fastcall IntersectLinePlane(float * out, float * line, float * plane);
void __cdecl MakeLine(float * out, float * start, float * end);
BOOL __fastcall AreParallel(float * first, float * second);
}

using namespace asm_diff;
namespace mine = engine_under_test;

const int kTrials = 40000;
const int kArena = 64;
float g_arena[kArena];
int g_true[16], g_false[16];   // how often each predicate answered, to show both sides were reached

// The kind of numbers a trial uses: 0 wide random, 1 small integers (exact ties and zeros), 2 special values,
// 3 small random.
int g_mode = 0;

float value() {
    // The only NaN is x86's default one (FFC00000), which invalid operations also make: with two different NaNs the
    // result depends on the operand order of a commutative ADDSS or MULSS, which the compiler may swap.
    static const uint32_t special[] = {0x00000000, 0x80000000, 0x3F800000, 0xBF800000, 0x7F800000, 0xFF800000,
                                       0xFFC00000, 0x00000001, 0x7149F2CA, 0x3F7E00D2};
    if (g_mode == 1) return (float)((int)(next_bits() % 5) - 2);
    if (g_mode == 2 && next_bits() % 6 == 0) {
        float result;
        memcpy(&result, &special[next_bits() % 10], 4);
        return result;
    }
    return next_float(g_mode == 3 ? 2.0f : 100.0f);
}

void fill_arena() {
    for (int i = 0; i < kArena; i++) g_arena[i] = value();
}

uint32_t bits_of(float f) {
    uint32_t bits;
    memcpy(&bits, &f, 4);
    return bits;
}

// call(false) runs the original, call(true) the C++; each returns its result as bits.
template <typename Call>
uint32_t compare(const char * what, int trial, Call call) {
    float start[kArena], after[kArena];
    memcpy(start, g_arena, sizeof g_arena);

    g_scratchFloat = 12345.0f;
    const uint32_t resultA = call(false);
    const float scratchA = g_scratchFloat;
    memcpy(after, g_arena, sizeof g_arena);

    memcpy(g_arena, start, sizeof g_arena);
    g_scratchFloat = 12345.0f;
    const uint32_t resultB = call(true);
    const float scratchB = g_scratchFloat;

    expect_same(what, &resultA, &resultB, 4, trial);
    expect_same(what, &scratchA, &scratchB, 4, trial);
    for (int i = 0; i < kArena; i++) expect_same(what, &after[i], &g_arena[i], 4, trial);
    memcpy(g_arena, start, sizeof g_arena);
    return resultA;
}

void count(int which, uint32_t result) {
    if (result) g_true[which]++;
    else g_false[which]++;
}

// An output pointer: none, its own place, or on top of one of the inputs (also shifted, for partial overlaps).
float * pick_output(float * own, float * first, float * second, bool mayBeNull) {
    switch (next_bits() % 6) {
    case 0: return mayBeNull ? nullptr : own;
    case 1: return first;
    case 2: return second;
    case 3: return first + 1;
    default: return own;
    }
}

void test_spheres_and_between(int trial) {
    float * a = g_arena, * b = g_arena + 16, * own = g_arena + 48;
    fill_arena();
    if (trial % 8 == 1) {   // touching spheres: distance squared equals the squared radius sum
        for (int i = 0; i < 3; i++) b[i] = a[i];
        b[0] = a[0] + 3.0f;
        b[3] = 1.0f;
        a[3] = 2.0f;
    }
    float * out = pick_output(own, a, b, true);
    count(0, compare("SpheresOverlap", trial, [&](bool m) {
        return (uint32_t)(m ? mine::SpheresOverlap(out, a, b) : SpheresOverlap(out, a, b));
    }));

    float * segment = g_arena + 24, * point = g_arena + 40;
    fill_arena();
    count(1, compare("IsPointBetween", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IsPointBetween(segment, point) : IsPointBetween(segment, point));
    }));
}

void test_lines(int trial) {
    float * a = g_arena, * b = g_arena + 16, * point = g_arena + 32, * own = g_arena + 48;
    float * own2 = g_arena + 56;

    fill_arena();
    float * out = pick_output(own, point, a, true);
    compare("DistanceToLine", trial, [&](bool m) {
        return bits_of(m ? mine::DistanceToLine(out, point, a) : DistanceToLine(out, point, a));
    });

    fill_arena();
    float * segment = pick_output(own, a, b, false);
    float * start = (trial & 1) ? a : segment + 4;
    float * end = (trial & 2) ? b : (trial & 4) ? segment + 8 : segment;
    if (trial % 32 == 3) end = start;   // zero length
    compare("MakeSegment", trial, [&](bool m) {
        if (m) mine::MakeSegment(segment, start, end);
        else MakeSegment(segment, start, end);
        return 0u;
    });
    compare("MakeLine", trial, [&](bool m) {
        if (m) mine::MakeLine(segment, start, end);
        else MakeLine(segment, start, end);
        return 0u;
    });

    // parallel and near-parallel directions, around the threshold one - tolerance
    fill_arena();
    const float threshold = g_oneData - g_toleranceData;
    const uint32_t kind = next_bits() % 5;
    if (kind == 0) {
        for (int i = 4; i < 7; i++) b[i] = a[i];
    } else if (kind == 1) {
        a[4] = 1.0f, a[5] = 0.0f, a[6] = 0.0f;
        uint32_t around = bits_of(threshold) + next_bits() % 5 - 2;
        memcpy(&b[4], &around, 4);
        if (next_bits() & 1) b[4] = -b[4];
        b[5] = 0.1f, b[6] = 0.0f;
    } else if (kind == 2) {   // unit directions, as the game's lines have
        MakeLine(a, point, point + 4);
        MakeLine(b, point + 8, point + 12);
    }
    count(2, compare("AreParallel", trial, [&](bool m) {
        return (uint32_t)(m ? mine::AreParallel(a, b) : AreParallel(a, b));
    }));

    float * outA = pick_output(own, a, b, true);
    float * outB = pick_output(own2, a, b, true);
    if (trial % 16 == 5) outB = outA;
    compare("DistanceBetweenLines", trial, [&](bool m) {
        return bits_of(m ? mine::DistanceBetweenLines(outA, outB, a, b) : DistanceBetweenLines(outA, outB, a, b));
    });
}

void test_planes(int trial) {
    float * plane = g_arena, * line = g_arena + 16, * point = g_arena + 32, * own = g_arena + 48;

    fill_arena();
    float * out = pick_output(own, point, plane, true);
    compare("DistanceToPlane", trial, [&](bool m) {
        return bits_of(m ? mine::DistanceToPlane(out, point, plane) : DistanceToPlane(out, point, plane));
    });

    fill_arena();
    const uint32_t kind = next_bits() % 6;
    if (kind == 0) plane[4] = plane[5] = plane[6] = 0.0f;
    if (kind == 1) {   // a line lying along the plane, with a negative zero in the dot product
        plane[4] = -0.0f, plane[5] = 1.0f, plane[6] = 0.0f;
        line[4] = 1.0f, line[5] = 0.0f, line[6] = 0.0f;
    }
    out = pick_output(own, line, plane, false);
    count(3, compare("IntersectLinePlane", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IntersectLinePlane(out, line, plane) : IntersectLinePlane(out, line, plane));
    }));

    fill_arena();
    float * a = g_arena + 16, * b = g_arena + 24, * c = g_arena + 40;
    float * result = g_arena;
    switch (next_bits() % 6) {
    case 0: result = a; break;
    case 1: result = b; break;
    case 2: result = c; break;
    case 3: a = result + 8; break;    // MakeTriangle: a corner on the pointer slots
    case 4: c = result + 1; break;
    default: break;
    }
    if (trial % 32 == 7) c = b;   // a degenerate triangle
    compare("MakePlane", trial, [&](bool m) {
        if (m) mine::MakePlane(result, a, b, c);
        else MakePlane(result, a, b, c);
        return 0u;
    });
    compare("MakeTriangle", trial, [&](bool m) {
        if (m) mine::MakeTriangle(result, a, b, c);
        else MakeTriangle(result, a, b, c);
        return 0u;
    });
}

void test_triangles(int trial) {
    float * triangle = g_arena, * b = g_arena + 16, * c = g_arena + 24, * point = g_arena + 40;
    fill_arena();
    memcpy(&triangle[8], &b, 4);
    memcpy(&triangle[9], &c, 4);
    if (next_bits() & 1) {   // a point inside (or near) the triangle, with the plane's own normal
        float u = (next_bits() % 1000) / 999.0f, v = (next_bits() % 1000) / 999.0f;
        if (u + v > 1.0f) u = 1.0f - u, v = 1.0f - v;
        for (int i = 0; i < 3; i++) point[i] = triangle[i] + (b[i] - triangle[i]) * u + (c[i] - triangle[i]) * v;
        const float ex = b[0] - triangle[0], ey = b[1] - triangle[1], ez = b[2] - triangle[2];
        const float fx = c[0] - triangle[0], fy = c[1] - triangle[1], fz = c[2] - triangle[2];
        triangle[4] = ey * fz - ez * fy;
        triangle[5] = ez * fx - ex * fz;
        triangle[6] = ex * fy - ey * fx;
        if (next_bits() % 4 == 0) triangle[4] = -triangle[4], triangle[5] = -triangle[5], triangle[6] = -triangle[6];
    }
    if (next_bits() % 4 == 0) triangle[4 + next_bits() % 3] = triangle[4 + next_bits() % 3];   // ties
    if (next_bits() % 16 == 0) point[0] = triangle[0], point[1] = triangle[1], point[2] = triangle[2];

    count(4, compare("IsInTriangleYZ", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IsInTriangleYZ(triangle, point) : IsInTriangleYZ(triangle, point));
    }));
    count(5, compare("IsInTriangleXZ", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IsInTriangleXZ(triangle, point) : IsInTriangleXZ(triangle, point));
    }));
    count(6, compare("IsInTriangleXY", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IsInTriangleXY(triangle, point) : IsInTriangleXY(triangle, point));
    }));
    count(7, compare("IsInTriangle", trial, [&](bool m) {
        return (uint32_t)(m ? mine::IsInTriangle(triangle, point) : IsInTriangle(triangle, point));
    }));
}

int main() {
    for (int trial = 0; trial < kTrials; trial++) {
        g_mode = next_bits() % 4;
        test_spheres_and_between(trial);
        test_lines(trial);
        test_planes(trial);
        test_triangles(trial);
    }
    for (int i = 0; i < 8; i++) printf("predicate %d: %d true, %d false\n", i, g_true[i], g_false[i]);
    return finish("CollisionPlane");
}
