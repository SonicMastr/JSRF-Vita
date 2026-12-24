// The view volume tests of DeviceLights.cpp with the volume's constants named: g_viewVolume, g_someMin and g_someMax
// there, a copy of them in the stage's list job (game/stage_list.h), which asks on another thread what the game thread
// asks later. A sphere is anything with x, y, z and w (the radius). COMISS of an unordered pair (a NaN) makes "ja"
// false and "jb" true, so the comparisons are written so that a NaN takes the same branch as in the original.
#pragma once

#include "engine.h"

namespace engine {

// 0x00153B70's body, for a sphere in view space. 0: a side of the volume has all of it outside. 1: none has. 2: none
// has, and part of it is nearer than the near plane.
//
// A side is a plane through the eye, given by two numbers: volume[side][1], its x or y at a depth of 1, and
// volume[side][0], how far along x or y a sphere of radius 1 reaches over it. The sides are top, left, right, bottom.
template <class Sphere>
inline unsigned classify_sphere(const Sphere & sphere, const float (*volume)[2], float near_plane) {
    const float x = sphere.x;
    if (x > 0.0f) {
        const float edge = x - sphere.w * volume[2][0];
        if (edge >= sphere.z * volume[2][1]) return 0;
    } else {
        const float edge = x + sphere.w * volume[1][0];
        if (!(edge > sphere.z * volume[1][1])) return 0;
    }
    const float y = sphere.y;
    if (y >= 0.0f) {
        const float edge = y - sphere.w * volume[0][0];
        if (edge >= sphere.z * volume[0][1]) return 0;
    } else {
        const float edge = y + sphere.w * volume[3][0];
        if (!(edge > sphere.z * volume[3][1])) return 0;
    }
    const float nearSide = sphere.z - sphere.w;
    return nearSide >= near_plane ? 1 : 2;
}

// 0x00153C50's body. The visibility of a sphere in view space: 0 unless z + radius > near_plane and not
// (z - radius >= far_plane), else classify_sphere.
template <class Sphere>
inline unsigned sphere_visibility(const Sphere & sphere, const float (*volume)[2], float near_plane, float far_plane) {
    const float z = sphere.z;
    const float farSide = z + sphere.w;
    const float nearSide = z - sphere.w;
    if (!(farSide > near_plane) || nearSide >= far_plane) return 0;
    return classify_sphere(sphere, volume, near_plane);
}

}  // namespace engine
