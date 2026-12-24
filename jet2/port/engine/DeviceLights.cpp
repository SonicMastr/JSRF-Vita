// MUSASHI/DeviceLights.cpp's assembly functions (0x00153180-0x00154250) in C++: the light range test, the view volume
// visibility tests, the screen projection and the matrix transpose. Each comment gives the assembly's order of
// operations, which the C++ keeps. COMISS of an unordered pair (a NaN) makes "ja" false and "jb" true, so the
// comparisons are written so that a NaN takes the same branch as in the original.
//
// The six CMGameGL methods never read `this`, so their bodies are free functions (which the assembly test can run
// beside the originals) and the methods at the end forward to them.
#include "engine.h"
#include "view_volume.h"
#if !defined(__i386__) && !defined(__x86_64__)
#include "view_volume_neon.h"
#endif

#include "MUSASHI/MGameGL.hpp"

JET2_ENGINE_BEGIN

// 0x00153180. Does the sphere (x, y, z, radius) reach into the range of the light? The squared distance from the
// light to the centre, summed as (dx*dx + dy*dy) + dz*dz, against (range + radius) squared. A NaN answers yes.
BOOL __cdecl IsSphereInLightRange(D3DLIGHT8 * light, D3DVECTOR4 * sphere) {
    const float dx = light->Position.x - sphere->x;
    const float dy = light->Position.y - sphere->y;
    const float dz = light->Position.z - sphere->z;
    const float reach = light->Range + sphere->w;
    const float distanceSquared = dx * dx + dy * dy + dz * dz;
    return distanceSquared > reach * reach ? 0 : 1;
}

// 0x00153B70. A sphere in view space against the sides of the view volume and the near plane (g_someMin): the work
// and the answers are engine::classify_sphere's.
UINT __fastcall ClassifySphere(D3DVECTOR4 * sphere) {
    return engine::classify_sphere(*sphere, g_viewVolume, g_someMin);
}

// 0x00153D00. 1 for a point in view space that no side of the view volume cuts off, else 0. A point has no radius, so
// only each side's slope counts, g_viewVolume[side][1].
UINT __fastcall IsPointInView(D3DVECTOR4 * point) {
    const float x = point->x;
    if (x > 0.0f) {
        if (x >= point->z * g_viewVolume[2][1]) return 0;
    } else {
        if (!(x > point->z * g_viewVolume[1][1])) return 0;
    }
    const float y = point->y;
    if (y >= 0.0f) {
        if (y >= point->z * g_viewVolume[0][1]) return 0;
    } else {
        if (!(y > point->z * g_viewVolume[3][1])) return 0;
    }
    return 1;
}

// 0x00153C50 (CMGameGL slot 0x9C). The visibility of a sphere in view space: 0 unless z + radius > g_someMin and
// not (z - radius >= g_someMax), else ClassifySphere (view_volume.h).
UINT __stdcall SphereVisibilityImpl(D3DVECTOR4 * sphere) {
    return engine::sphere_visibility(*sphere, g_viewVolume, g_someMin, g_someMax);
}

// 0x00153CA0 (CMGameGL slot 0xA4). Asks it of a sphere in world space, whose place in view space it leaves in
// g_viewSphere. TransformVertex writes that x, y and z and keeps ECX and EDX; the radius is copied behind it.
UINT __stdcall WorldSphereVisibilityImpl(D3DVECTOR4 * sphere) {
    TransformVertex(&g_viewSphere.x, &sphere->x);
    memcpy(&g_viewSphere.w, &sphere->w, sizeof g_viewSphere.w);
    const float z = g_viewSphere.z;
    const float farSide = z + sphere->w;
    const float nearSide = z - sphere->w;
    if (!(farSide > g_someMin) || nearSide >= g_someMax) return 0;
    return (ClassifySphere)(&g_viewSphere);
}

// 0x00153DB0 (CMGameGL slot 0x98). The visibility of a point in view space.
UINT __stdcall PointVisibilityImpl(D3DVECTOR4 * point) {
    const float z = point->z;
    if (!(z > g_someMin) || z >= g_someMax) return 0;
    return (IsPointInView)(point);
}

// 0x00153DF0 (CMGameGL slot 0xA0). Asks it of a point in world space, whose place in view space it leaves in
// g_viewPoint; w there stays what it was.
UINT __stdcall WorldPointVisibilityImpl(D3DVECTOR4 * point) {
    TransformVertex(&g_viewPoint.x, &point->x);
    const float z = g_viewPoint.z;
    if (!(z > g_someMin) || z >= g_someMax) return 0;
    return (IsPointInView)(&g_viewPoint);
}

// 0x00154130 (CMGameGL slot 0x90). Projects a view space point to the screen with the reciprocal estimate of z
// (RCPSS): out = (v.x * r * scaleX + centreX, v.y * r * scaleY + centreY). Every read precedes the two stores.
void __stdcall projectHomogeneousImpl(float * out, D3DVECTOR * v) {
    const float inverseZ = engine::reciprocal_estimate(v->z);
    const float x = v->x * inverseZ * g_someHomogeneousScalingFactorX + g_viewportCentreX;
    const float y = v->y * inverseZ * g_someHomogeneousScalingFactorY + g_viewportCentreY;
    out[0] = x;
    out[1] = y;
}

// 0x00154180 (CMGameGL slot 0x94). The inverse: a screen position and a depth (size) to view space,
// (position - centre) * size * (reciprocal estimate of the scale). size is stored as out[2].
void __stdcall UnprojectHomogeneousImpl(float * out, float * position, float size) {
    const float dx = (position[0] - g_viewportCentreX) * size;
    const float dy = (position[1] - g_viewportCentreY) * size;
    const float x = dx * engine::reciprocal_estimate(g_someHomogeneousScalingFactorX);
    const float y = dy * engine::reciprocal_estimate(g_someHomogeneousScalingFactorY);
    out[0] = x;
    out[1] = y;
    memcpy(&out[2], &size, sizeof size);
}

// 0x00154250. Transposes the matrix in place, swapping the six pairs as raw 32-bit words.
void __fastcall transpose(D3DMATRIX * mat) {
    float * cells = &mat->_11;
    static const unsigned char kPairs[6][2] = {{1, 4}, {2, 8}, {3, 12}, {6, 9}, {7, 13}, {11, 14}};
    for (int i = 0; i < 6; i++) {
        uint32_t upper, lower;
        memcpy(&upper, &cells[kPairs[i][0]], sizeof upper);
        memcpy(&lower, &cells[kPairs[i][1]], sizeof lower);
        memcpy(&cells[kPairs[i][1]], &upper, sizeof upper);
        memcpy(&cells[kPairs[i][0]], &lower, sizeof lower);
    }
}

JET2_ENGINE_END

#ifndef JET2_ENGINE_TEST

UINT __stdcall CMGameGL::SphereVisibility(D3DVECTOR4 * sphere) {
#if !defined(__i386__) && !defined(__x86_64__)
    // view_volume_neon.h: SphereVisibilityImpl's test with one value read back by the core
    return engine::sphere_visibility_neon(vld1q_f32(&sphere->x), g_viewVolume, &g_someMin, &g_someMax);
#else
    return SphereVisibilityImpl(sphere);
#endif
}

UINT __stdcall CMGameGL::WorldSphereVisibility(D3DVECTOR4 * sphere) {
    return WorldSphereVisibilityImpl(sphere);
}

UINT __stdcall CMGameGL::PointVisibility(D3DVECTOR4 * point) {
    return PointVisibilityImpl(point);
}

UINT __stdcall CMGameGL::WorldPointVisibility(D3DVECTOR4 * point) {
    return WorldPointVisibilityImpl(point);
}

void __stdcall CMGameGL::projectHomogeneous(float * out, D3DVECTOR * v) {
    projectHomogeneousImpl(out, v);
}

void __stdcall CMGameGL::UnprojectHomogeneous(float * out, float * position, float size) {
    UnprojectHomogeneousImpl(out, position, size);
}

#endif
