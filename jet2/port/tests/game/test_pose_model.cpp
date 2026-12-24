// jet2/port/game/cars_patches.py's POSE_EDITS: CSysColiManager::TransformModel with the posing in one NEON loop
// (engine/GameLoops.cpp, over the neon_shim) leaves the same vertices in the same buffer, and the same bounds, as the
// game's loop of TransformVertex and its PointsBounds. The functions are the game's text, written by test_pose_model.py
// into a folder outside the repository (original.inc: without the edits; patched.inc: with them).
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <random>
#include <vector>

typedef unsigned int UINT;
struct D3DVECTOR { float x, y, z; };
struct AABB { D3DVECTOR min, max; };

static float g_matrix[16];
static float * GetCurrentMatrixPointer() { return g_matrix; }

// MatrixStack.cpp's transform_point (TransformVertex, 0x001BAB20), one lane at a time
static void TransformVertex(float * out, float * v) {
    const float x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; i++) {
        out[i] = (x * g_matrix[i] + g_matrix[12 + i]) + (y * g_matrix[4 + i] + z * g_matrix[8 + i]);
    }
}
// MUSASHI/MMath.cpp, 0x0014C850 and 0x0014C870, which PointsBounds calls
static float fmax(float x, float y, int) { return !(y >= x) ? x : y; }
static float fmin(float x, float y, int) { return y >= x ? x : y; }
#define fmin(a, b) fmin(a, b, 0)
#define fmax(a, b) fmax(a, b, 0)

struct ObjectCollisionModel {
    AABB bounds;
    int frame;
    D3DVECTOR * source;
    D3DVECTOR * vertices[2];
    UINT vertexCnt;
};

#define WORLD(space)                                                                                                  \
    namespace space {                                                                                                 \
    struct CSysColiManager {                                                                                          \
        void PointsBounds(AABB * outBounds, D3DVECTOR * points, UINT cnt);                                            \
        void TransformModel(ObjectCollisionModel * model);                                                            \
    };                                                                                                                \
    }

WORLD(original)
WORLD(patched)

void jet2_points_bounds(float * out_min, float * out_max, const float * points, uint32_t count);
void jet2_pose_vertices(float * out, const float * source, uint32_t count, const float * matrix, float * out_min,
                        float * out_max);

namespace original {
#include "original.inc"
}
namespace patched {
#include "patched.inc"
}

namespace {

std::mt19937 g_random(20261224);

float some() {
    const uint32_t roll = g_random() % 64;
    if (roll == 0) return INFINITY;
    if (roll == 1) return NAN;
    return (float)((int)(g_random() % 200001) - 100000) * 0.001f;
}

struct Side {
    std::vector<D3DVECTOR> source, vertices[2];
    ObjectCollisionModel model;
    void lay(const std::vector<D3DVECTOR> & from) {
        source = from;
        for (auto & buffer : vertices) buffer.assign(from.size() + 1, D3DVECTOR{7.0f, 8.0f, 9.0f});
        model = {{{0, 0, 0}, {0, 0, 0}}, 0, source.data(), {vertices[0].data(), vertices[1].data()}, (UINT)from.size()};
    }
};

// NaNs compare as one: the NEON unit gives the default NaN
uint32_t bits(float value) {
    uint32_t out;
    memcpy(&out, &value, 4);
    return value != value ? 0x7FC00000u : out;
}

unsigned long g_differences;
void same(const D3DVECTOR & a, const D3DVECTOR & b) {
    if (bits(a.x) != bits(b.x) || bits(a.y) != bits(b.y) || bits(a.z) != bits(b.z)) g_differences++;
}

}  // namespace

int main() {
    original::CSysColiManager before;
    patched::CSysColiManager after;
    unsigned long poses = 0;
    for (int round = 0; round < 3000; round++) {
        std::vector<D3DVECTOR> source(g_random() % 40);
        for (D3DVECTOR & v : source) v = {some(), some(), some()};
        static Side a, b;
        a.lay(source);
        b.lay(source);
        // several ticks: the two buffers take turns
        for (int tick = 0; tick < 5; tick++) {
            for (float & m : g_matrix) m = some() * 0.02f;
            before.TransformModel(&a.model);
            after.TransformModel(&b.model);
            poses++;
            if (a.model.frame != b.model.frame) g_differences++;
            same(a.model.bounds.min, b.model.bounds.min);
            same(a.model.bounds.max, b.model.bounds.max);
            for (int f = 0; f < 2; f++) {
                for (size_t i = 0; i <= source.size(); i++) same(a.vertices[f][i], b.vertices[f][i]);
            }
        }
    }
    before.TransformModel(nullptr);
    after.TransformModel(nullptr);
    printf("posed models: %lu poses compared, %lu differences\n", poses, g_differences);
    return g_differences != 0;
}
