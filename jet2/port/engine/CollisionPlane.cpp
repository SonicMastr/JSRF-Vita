// MUSASHI/CollisionPlane.cpp's assembly functions (0x0014B7A0-0x0014C29F) in C++: sphere, line, triangle and plane
// helpers. Each comment gives the assembly's order of operations, which the C++ keeps. A plane or line record is
// eight floats: a point [0..2], the distance [3] (planes) and the unit normal or direction [4..6].
//
// COMISS a, b followed by a jump: JA is a > b, JAE is a >= b, JB is !(a >= b), JBE is !(a > b), JE is
// !(a < b || a > b). The unordered (NaN) case takes JB, JBE and JE.
#include "engine.h"

#include "MUSASHI/CollisionPlane.hpp"

// The unit's writable constants and its result dword, defined by the decompilation's copy of the unit.
extern DWORD g_absMaskData;        // 0x0022E57C
extern float g_toleranceData;      // 0x0022E580
extern float g_oneData;            // 0x0022E584
extern DWORD g_absMaskData2_MAYBE; // 0x0022E588
extern float g_scratchFloat;       // 0x00264B80

JET2_ENGINE_BEGIN

namespace {

// The unit's read-only copy of the same constants (0x001E0E90, 0x001E0E94, 0x001E0E98). They are const at file scope
// there, so they have internal linkage and cannot be named from here.
const float kParallelTolerance = 0.0078f;
const float kParallelOne = 1.0f;
const DWORD kParallelAbsMask = 0x7FFFFFFF;

// ANDPS of a scalar with a mask: clearing the sign bit gives the absolute value.
inline float and_bits(float value, DWORD mask) {
    uint32_t bits;
    std::memcpy(&bits, &value, 4);
    bits &= mask;
    std::memcpy(&value, &bits, 4);
    return value;
}

// The second or third corner of a TrianglePlane: a pointer stored at +0x20 or +0x24 (float index 8 or 9).
inline const float * corner(const float * triangle, int index) {
    const float * vertex;
    std::memcpy(&vertex, triangle + index, sizeof(vertex));
    return vertex;
}

// The three edge tests of 0x0014B9B0, 0x0014BAB0 and 0x0014BBB0 on the axes (u, v). (a, b, c) are the corners
// relative to the point. When the normal's dropped component is not below zero (COMISS n, 0; JB not taken) every
// cross product must not be below zero (JB fails it); otherwise none may be above zero (JA fails it).
inline BOOL is_inside_projected(const float * triangle, const float * point, int u, int v, int normalIndex) {
    const float * b = corner(triangle, 8);
    const float * c = corner(triangle, 9);
    const float au = triangle[u] - point[u], av = triangle[v] - point[v];
    const float bu = b[u] - point[u], bv = b[v] - point[v];
    const float cu = c[u] - point[u], cv = c[v] - point[v];
    if (triangle[normalIndex] >= 0.0f) {
        if (!(au * bv >= av * bu)) return 0;
        if (!(bu * cv >= bv * cu)) return 0;
        if (!(cu * av >= cv * au)) return 0;
        return 1;
    }
    if (au * bv > av * bu) return 0;
    if (bu * cv > bv * cu) return 0;
    if (cu * av > cv * au) return 0;
    return 1;
}

// Start [0..2] and the direction [4..6] of MakeSegment and MakeLine: (end - start) times RSQRTSS of the squared
// length, summed (x*x + y*y) + z*z.
inline void store_direction(float * out, float dx, float dy, float dz) {
    const float scale = engine::reciprocal_sqrt_estimate((dx * dx + dy * dy) + dz * dz);
    out[4] = dx * scale;
    out[5] = dy * scale;
    out[6] = dz * scale;
}

}  // namespace

// 0x0014B7A0. Spheres are (x, y, z, radius). The squared centre distance (x + y) + z, of A - B, goes to out when it
// is not null; the result is false only when it is above the squared sum of the radii (CMOVA).
BOOL __fastcall SpheresOverlap(float * out, float * sphereA, float * sphereB) {
    const float x = sphereA[0] - sphereB[0];
    const float y = sphereA[1] - sphereB[1];
    const float z = sphereA[2] - sphereB[2];
    const float radii = sphereA[3] + sphereB[3];
    const float distanceSquared = (x * x + y * y) + z * z;
    const float limit = radii * radii;
    if (out) out[0] = distanceSquared;
    return !(distanceSquared > limit);
}

// 0x0014B800. True unless dot(start - point, end - point) is above zero (JA). The segment's end is at float 8.
BOOL __fastcall IsPointBetween(float * segment, float * point) {
    const float x = (segment[0] - point[0]) * (segment[8] - point[0]);
    const float y = (segment[1] - point[1]) * (segment[9] - point[1]);
    const float z = (segment[2] - point[2]) * (segment[10] - point[2]);
    return !((x + y) + z > 0.0f);
}

// 0x0014B860. The foot of the perpendicular from point to line: start + direction * t, where
// t = 0 - ((y + x) + z) of (start - point) * direction. It is stored in out (when not null) and then point is read
// again, so the interleaving matters when out is point.
float __fastcall DistanceToLine(float * out, float * point, float * line) {
    const float wx = (line[0] - point[0]) * line[4];
    const float wy = (line[1] - point[1]) * line[5];
    const float wz = (line[2] - point[2]) * line[6];
    const float t = 0.0f - ((wy + wx) + wz);
    const float footX = line[4] * t + line[0];
    const float footY = line[5] * t + line[1];
    const float footZ = line[6] * t + line[2];
    if (out) {
        out[0] = footX;
        out[1] = footY;
        out[2] = footZ;
    }
    const float dx = footX - point[0];
    const float dy = footY - point[1];
    const float dz = footZ - point[2];
    g_scratchFloat = std::sqrt((dx * dx + dy * dy) + dz * dz);
    return g_scratchFloat;
}

// 0x0014B910. A segment record: start [0..2], unit direction [4..6], end [8..10]. All inputs are read first; start
// and end are stored before the direction.
void __cdecl MakeSegment(float * out, float * start, float * end) {
    const float sx = start[0], sy = start[1], sz = start[2];
    const float ex = end[0], ey = end[1], ez = end[2];
    out[0] = sx;
    out[1] = sy;
    out[2] = sz;
    out[8] = ex;
    out[9] = ey;
    out[10] = ez;
    store_direction(out, ex - sx, ey - sy, ez - sz);
}

// 0x0014B9B0. Point in triangle, projected on the y-z plane; the sense is the sign of the normal's x.
BOOL __fastcall IsInTriangleYZ(float * triangle, float * point) {
    return is_inside_projected(triangle, point, 1, 2, 4);
}

// 0x0014BAB0. Projected on the z-x plane; the sense is the sign of the normal's y.
BOOL __fastcall IsInTriangleXZ(float * triangle, float * point) {
    return is_inside_projected(triangle, point, 2, 0, 5);
}

// 0x0014BBB0. Projected on the x-y plane; the sense is the sign of the normal's z.
BOOL __fastcall IsInTriangleXY(float * triangle, float * point) {
    return is_inside_projected(triangle, point, 0, 1, 6);
}

// 0x0014BCB0. Drops the axis of the largest absolute normal component (JB comparisons, so ties keep the earlier
// axis and NaN goes to the later one).
BOOL __fastcall IsInTriangle(float * triangle, float * point) {
    const DWORD mask = g_absMaskData;
    const float x = and_bits(triangle[4], mask);
    const float y = and_bits(triangle[5], mask);
    const float z = and_bits(triangle[6], mask);
    if (x >= y) {
        if (x >= z) return IsInTriangleYZ(triangle, point);
        return IsInTriangleXY(triangle, point);
    }
    if (y >= z) return IsInTriangleXZ(triangle, point);
    return IsInTriangleXY(triangle, point);
}

// 0x0014BD00. d = plane distance - ((x + y) + z) of normal * point, kept in g_scratchFloat; out (when not null) is
// normal * d + point. Returns |d|.
float __fastcall DistanceToPlane(float * out, float * point, float * plane) {
    const float nx = plane[4], ny = plane[5], nz = plane[6];
    const float d = plane[3] - ((nx * point[0] + ny * point[1]) + nz * point[2]);
    g_scratchFloat = d;
    if (out) {
        const float x = nx * d + point[0];
        const float y = ny * d + point[1];
        const float z = nz * d + point[2];
        out[0] = x;
        out[1] = y;
        out[2] = z;
    }
    return std::fabs(g_scratchFloat);
}

// 0x0014BD80. A plane through A, B, C: the point A (copied as bits), the unit normal of (B - A) x (C - B) scaled by
// RSQRTSS of (z*z + x*x) + y*y, and the distance (x + y) + z of point * normal. All inputs are read before the first
// store.
void __cdecl MakePlane(float * out, float * vertexA, float * vertexB, float * vertexC) {
    const float ex = vertexC[0] - vertexB[0], ey = vertexC[1] - vertexB[1], ez = vertexC[2] - vertexB[2];
    const float wx = vertexB[0] - vertexA[0], wy = vertexB[1] - vertexA[1], wz = vertexB[2] - vertexA[2];
    uint32_t point[3];
    std::memcpy(point, vertexA, sizeof(point));
    std::memcpy(out, point, sizeof(point));

    const float nx = wy * ez - ey * wz;
    const float ny = wz * ex - ez * wx;
    const float nz = wx * ey - ex * wy;
    const float scale = engine::reciprocal_sqrt_estimate((nz * nz + nx * nx) + ny * ny);
    const float ux = nx * scale, uy = ny * scale, uz = nz * scale;

    const float px = out[0], py = out[1], pz = out[2];
    out[4] = ux;
    out[5] = uy;
    out[6] = uz;
    out[3] = (px * ux + py * uy) + pz * uz;
}

// 0x0014BE70. Stores the second and third corners' addresses at +0x20 and +0x24, then tail-jumps to MakePlane (which
// therefore reads its inputs after these two stores).
void __cdecl MakeTriangle(float * plane, float * cornerA, float * cornerB, float * cornerC) {
    std::memcpy(plane + 8, &cornerB, sizeof(cornerB));
    std::memcpy(plane + 9, &cornerC, sizeof(cornerC));
    MakePlane(plane, cornerA, cornerB, cornerC);
}

// 0x0014BE90. The closest points of two lines and the distance between them (through g_scratchFloat). c is the
// dot of the directions, (x + y) + z. When |c| is above one - tolerance (JA) the lines count as parallel: the point
// on A is its start and the point on B is that start's projection. Otherwise, with r = startB - startA,
// d1 = dirA . r, d2 = dirB . r: t = (d1 - c * d2) / (1 - c * c) and s = c * t - d2. Each output may be null.
float __cdecl DistanceBetweenLines(float * outPointA, float * outPointB, float * lineA, float * lineB) {
    const float c = (lineA[4] * lineB[4] + lineA[5] * lineB[5]) + lineA[6] * lineB[6];
    const float limit = g_oneData - g_toleranceData;
    float ax, ay, az;
    float bx, by, bz;
    float dx, dy, dz;
    if (and_bits(c, g_absMaskData2_MAYBE) > limit) {
        ax = lineA[0];
        ay = lineA[1];
        az = lineA[2];
        const float t = ((ax - lineB[0]) * lineB[4] + (ay - lineB[1]) * lineB[5]) + (az - lineB[2]) * lineB[6];
        bx = lineB[4] * t + lineB[0];
        by = lineB[5] * t + lineB[1];
        bz = lineB[6] * t + lineB[2];
        dx = ax - bx;
        dy = ay - by;
        dz = az - bz;
    } else {
        const float rx = lineB[0] - lineA[0], ry = lineB[1] - lineA[1], rz = lineB[2] - lineA[2];
        const float d1 = (lineA[4] * rx + lineA[5] * ry) + lineA[6] * rz;
        const float d2 = (lineB[4] * rx + lineB[5] * ry) + lineB[6] * rz;
        const float t = (d1 - c * d2) / (g_oneData - c * c);
        const float s = c * t - d2;
        ax = lineA[4] * t + lineA[0];
        ay = lineA[5] * t + lineA[1];
        az = lineA[6] * t + lineA[2];
        bx = lineB[4] * s + lineB[0];
        by = lineB[5] * s + lineB[1];
        bz = lineB[6] * s + lineB[2];
        dx = bx - ax;
        dy = by - ay;
        dz = bz - az;
    }
    if (outPointA) {
        outPointA[0] = ax;
        outPointA[1] = ay;
        outPointA[2] = az;
    }
    if (outPointB) {
        outPointB[0] = bx;
        outPointB[1] = by;
        outPointB[2] = bz;
    }
    g_scratchFloat = std::sqrt((dx * dx + dy * dy) + dz * dz);
    return g_scratchFloat;
}

// 0x0014C100. Where the line meets the plane. c = (x + y) + z of plane normal * line direction; when c is zero or
// NaN (JE) returns 0 and leaves out alone. Else t = (distance - normal . start) * RCPSS(c), out = direction * t +
// start, returns 1.
BOOL __fastcall IntersectLinePlane(float * out, float * line, float * plane) {
    const float nx = plane[4], ny = plane[5], nz = plane[6];
    const float c = (nx * line[4] + ny * line[5]) + nz * line[6];
    if (!(c < 0.0f || c > 0.0f)) return 0;
    const float scale = engine::reciprocal_estimate(c);
    const float t = (plane[3] - ((nx * line[0] + ny * line[1]) + nz * line[2])) * scale;
    const float x = line[4] * t + line[0];
    const float y = line[5] * t + line[1];
    const float z = line[6] * t + line[2];
    out[0] = x;
    out[1] = y;
    out[2] = z;
    return 1;
}

// 0x0014C1C0. A line record: start [0..2] and unit direction [4..6] towards end. All inputs are read first.
void __cdecl MakeLine(float * out, float * start, float * end) {
    const float sx = start[0], sy = start[1], sz = start[2];
    const float ex = end[0], ey = end[1], ez = end[2];
    out[0] = sx;
    out[1] = sy;
    out[2] = sz;
    store_direction(out, ex - sx, ey - sy, ez - sz);
}

// 0x0014C250. True when |(x + y) + z of the two normals' products| is at least one - tolerance (JB gives false,
// also for NaN).
BOOL __fastcall AreParallel(float * first, float * second) {
    const float dot = (first[4] * second[4] + first[5] * second[5]) + first[6] * second[6];
    return and_bits(dot, kParallelAbsMask) >= kParallelOne - kParallelTolerance;
}

JET2_ENGINE_END
