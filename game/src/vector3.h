#pragma once
// Three packed floats, the game's vector in memory: positions, directions, normals. The math library and MMATRIX take
// and write them through pointers (spec M9 §4, M10 §4).

namespace game {

struct Vector3 {
    float x, y, z;
};
static_assert(sizeof(Vector3) == 12, "three packed floats");

}  // namespace game
