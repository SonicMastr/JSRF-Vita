// Whether a mesh's box is wholly outside the view volume (M68). It is asked after the game's sphere test, which keeps
// long flat meshes of a street whose spheres reach far past them. view_box_neon.h is the same test in NEON.
#pragma once

#include <math.h>

namespace engine {

// An axis-aligned box in a mesh's own space: its centre and its half extents. centre[3] is 1 when there is a box and 0
// when there is none (game/mesh_boxes.h); the box test reads neither fourth word.
struct Box {
    float centre[4];
    float half[4];
};

// A box counts as beyond a plane only when it is farther than this part of the numbers it is made of: room for the
// rounding of these sums and the GPU's, and for the pixels at the screen's edge.
constexpr float kBoxMargin = 1.0f / 256.0f;

// True when every point of the box, taken through matrix, is beyond one plane of the view volume, so nothing inside the
// box can be seen. A box across the planes, or one outside only a corner of the volume, is not outside.
//
// matrix is the one the mesh's vertices are drawn under, the view's product with the object's, as the matrix stack
// holds it: sixteen floats, rows 0 to 2 the axes and row 3 the translation, so a point is x * row0 + y * row1 +
// z * row2 + row3. It has to be affine (column 3 = 0, 0, 0, 1), else the answer is false.
//
// The planes are classify_sphere's (view_volume.h): each side passes through the eye with the slope volume[side][1] (x
// or y at a depth of 1), the sides being top, left, right and bottom; near_plane and far_plane are depths. A side's
// reach for a sphere, volume[side][0], is not needed.
//
// A NaN or an infinity anywhere answers false.
inline bool box_outside(const Box & box, const float * matrix, const float (*volume)[2], float near_plane,
                        float far_plane) {
    if (!(matrix[3] == 0.0f && matrix[7] == 0.0f && matrix[11] == 0.0f && matrix[15] == 1.0f)) return false;

    // the box in view space: its centre, and the three half axes that reach from it
    float centre[3], axis[3][3];
    for (int k = 0; k < 3; k++) {
        centre[k] = matrix[12 + k] + matrix[k] * box.centre[0];
        centre[k] = centre[k] + matrix[4 + k] * box.centre[1];
        centre[k] = centre[k] + matrix[8 + k] * box.centre[2];
        axis[0][k] = matrix[k] * box.half[0];
        axis[1][k] = matrix[4 + k] * box.half[1];
        axis[2][k] = matrix[8 + k] * box.half[2];
    }

    // Every number is finite: x - x is zero, but NaN for an infinity and a NaN, and a NaN stays in a sum. (A sum of the
    // numbers themselves could overflow to infinity although each of them is finite.)
    float nothing = (near_plane - near_plane) + (far_plane - far_plane);
    for (int k = 0; k < 3; k++) {
        nothing += (centre[k] - centre[k]) + (axis[0][k] - axis[0][k]) + (axis[1][k] - axis[1][k]) +
                   (axis[2][k] - axis[2][k]);
    }
    for (int side = 0; side < 4; side++) nothing += volume[side][1] - volume[side][1];
    if (!(nothing == 0.0f)) return false;

    // A side: the side's plane is "coordinate = slope * z". Beyond it is above it (top, right: sign 1) or below it
    // (left, bottom: sign -1). The centre's distance beyond, less what the half axes reach back, has to be positive.
    static const int kCoordinate[4] = {1, 0, 0, 1};       // top and bottom are y, left and right x
    static const float kSign[4] = {1.0f, -1.0f, 1.0f, -1.0f};
    for (int side = 0; side < 4; side++) {
        const int c = kCoordinate[side];
        const float slope = volume[side][1];
        const float sloped = slope * centre[2];
        const float value = (centre[c] - sloped) * kSign[side];
        const float reach = fabsf(axis[0][c] - slope * axis[0][2]) + fabsf(axis[1][c] - slope * axis[1][2]) +
                            fabsf(axis[2][c] - slope * axis[2][2]);
        const float margin = kBoxMargin * (fabsf(centre[c]) + fabsf(sloped) + reach);
        if (value - reach > margin) return true;
    }

    // near and far: z itself
    const float reach = fabsf(axis[0][2]) + fabsf(axis[1][2]) + fabsf(axis[2][2]);
    const float limits[2] = {near_plane, far_plane};
    static const float kBeyond[2] = {-1.0f, 1.0f};        // nearer than the near plane, farther than the far one
    for (int plane = 0; plane < 2; plane++) {
        const float value = (centre[2] - limits[plane]) * kBeyond[plane];
        const float margin = kBoxMargin * (fabsf(limits[plane]) + fabsf(centre[2]) + reach);
        if (value - reach > margin) return true;
    }
    return false;
}

}  // namespace engine
