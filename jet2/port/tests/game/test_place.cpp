// The walks' matrices in registers (jet2/port/game/place_walks.h, place_patches.py) beside the game's
// statements. Every patched place runs both ways on equal random matrix stacks and items and must leave the same stack
// up to its top and the same stored matrices. The game's texts are written by test_place.py into a folder outside the repository; the matrix library
// is jet2/port/engine/MatrixStack.cpp with its NEON paths over the shim.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>

#include <arm_neon.h>

#include "MUSASHI/MMath.hpp"

typedef unsigned int UINT;

namespace engine_under_test {
void PushMatrix();
void PopMatrix();
void StoreMatrix(float * out);
void SetTranslateTransformedCoord(float * v);
void TranslateTransformed(float * v);
void TranslateY(float a);
void IdentityRotate();
void RotateCoord(int * angles, int order);
void ScaleCoord(float * v);
void Scale(float x, float y, float z);
void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,
                      const int * third, const float * scale, float * store);
void jet2_billboard_bone(float * out, const float * v);
}  // namespace engine_under_test
using namespace engine_under_test;

// The matrix library's globals.
static float g_stack[16][16];
static float * g_head;
float * * g_lplpCurrentMatrix = &g_head;
float * g_lpMatrixStackBase = &g_stack[0][0];
float g_MMatrixScratchVectors[2][4];
extern float const g_fThrees[2] = {3.3333f, 0.3f};
static D3DVECTOR4 g_one = {1.0f, 1.0f, 1.0f, 1.0f};
D3DVECTOR4 * g_lpMMatrix1Vector = &g_one;
static float g_lookAt[16];
float * g_lpMMatrixLookAt = g_lookAt;
static MGLSINCOS g_table[4096];
MGLSINCOS * s_lpSinCosTable = g_table;
// engine.h's estimates, which only LookAt and InverseMatrix use (not run here).
float32x2_t vrecpe_f32(float32x2_t) { abort(); }
float32x2_t vmul_f32(float32x2_t, float32x2_t) { abort(); }
float32x2_t vrecps_f32(float32x2_t, float32x2_t) { abort(); }
float32x2_t vrsqrte_f32(float32x2_t) { abort(); }
float32x2_t vrsqrts_f32(float32x2_t, float32x2_t) { abort(); }
float vget_lane_f32(float32x2_t, int) { abort(); }

static int g_place_on;
static int jet2_m50_place_on() { return g_place_on; }

struct ProgressMatrix {
    float m[16];
};
struct ProgressMesh {
    D3DVECTOR4 sphere;
    ProgressMatrix nodeMatrix;
};
struct Progress {
    ProgressMesh * secondMesh;
    ProgressMesh * meshes;
    ProgressMatrix * matrices;
};

struct Item {
    D3DVECTOR translation, position;
    int rotation[3];
    struct {
        float scale[3];
        int angles[3];
    } placement;
    int angles[3], extraAngles_MAYBE[3];
    float scale, lift;
    float poseMatrix[16], matrix[16];
    struct {
        DWORD flags;
    } data;
    Progress * model;
};

// The same item with three scales, as the stage objects have them (a pickup has one).
struct Object : Item {
    float scale[3];
};

struct Walk {
    Object * items;
    Object * objects;
    Item * allocatedPickups;
    unsigned i, k;
#include "places.inc"
};
#include "table.inc"

namespace {

std::mt19937 g_random(50);
int g_failures;

float any_float() {
    switch (g_random() % 12) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return 1.0f;
        default: break;
    }
    const float value = static_cast<float>(static_cast<int32_t>(g_random())) / 2147483648.0f;
    return value * (g_random() % 6 == 0 ? 0.001f : 40.0f);
}

int any_angle() {
    switch (g_random() % 5) {
        case 0: return 0;
        case 1: return static_cast<int>(g_random() % 32) - 16;
        default: return static_cast<int16_t>(g_random());
    }
}

void fill(float * p, int n) {
    for (int i = 0; i < n; i++) p[i] = any_float();
}

void random_matrix(float * m) {
    fill(m, 16);
    if (g_random() % 2) {   // near a view matrix: small rotation part, the eye at some distance
        for (int i = 0; i < 12; i++) m[i] /= 20.0f;
        m[14] = fabsf(m[14]) * 10.0f;
    }
}

void random_item(Item & item) {
    fill(&item.translation.x, 3);
    fill(&item.position.x, 3);
    fill(item.placement.scale, 3);
    fill(item.poseMatrix, 16);
    fill(item.matrix, 16);
    for (int i = 0; i < 3; i++) {
        item.rotation[i] = any_angle();
        item.placement.angles[i] = any_angle();
        item.angles[i] = any_angle();
        item.extraAngles_MAYBE[i] = any_angle();
    }
    item.scale = any_float();
    item.lift = any_float();
    item.data.flags = g_random() % 2 ? 0x20000000u | g_random() : g_random() & ~0x20000000u;
}

// The stack as far as its top, and where the top is.
struct Stack {
    float cells[16][16];
    ptrdiff_t head;
    void take() {
        head = (g_head - &g_stack[0][0]) / 16;
        memcpy(cells, g_stack, sizeof cells);
    }
    bool same(const Stack & other) const { return head == other.head && memcmp(cells, other.cells, (head + 1) * 64) == 0; }
};

void start_stack() {
    for (auto & matrix : g_stack) random_matrix(matrix);
    g_head = &g_stack[g_random() % 10][0];
}

constexpr int kItems = 3, kBones = 3;

struct World {
    Object items[kItems];
    Item pickups[kItems];
    ProgressMesh meshes[kBones];
    ProgressMatrix matrices[kBones];
    Progress model;
};

// The pointers of a world's items into the world itself (a copy of a world keeps the other's).
void point_at(World & world) {
    world.model = {nullptr, world.meshes, world.matrices};
    for (int n = 0; n < kItems; n++) world.items[n].model = &world.model;
}

void random_world(World & world) {
    memset(&world, 0, sizeof world);
    for (int b = 0; b < kBones; b++) {
        fill(world.meshes[b].nodeMatrix.m, 16);
        fill(&world.meshes[b].sphere.x, 4);
        fill(world.matrices[b].m, 16);
    }
    for (int n = 0; n < kItems; n++) {
        random_item(world.items[n]);
        fill(world.items[n].scale, 3);
        random_item(world.pickups[n]);
    }
    point_at(world);
}

void check_places(unsigned trial) {
    static World start, run, results[2];
    for (size_t n = 0; n < sizeof kPlaces / sizeof kPlaces[0]; n++) {
        random_world(start);
        start_stack();
        Stack before, after[2];
        before.take();
        Walk walk = {run.items, run.items, run.pickups, g_random() % kItems, g_random() % kBones};
        for (int way = 0; way < 2; way++) {
            run = start;
            point_at(run);
            memcpy(g_stack, before.cells, sizeof g_stack);
            g_head = &g_stack[before.head][0];
            g_place_on = way;
            (walk.*kPlaces[n])();
            after[way].take();
            results[way] = run;
        }
        if (!after[0].same(after[1]) || memcmp(&results[0], &results[1], sizeof run) != 0) {
            printf("test_place: place %zu differs, trial %u\n", n, trial);
            g_failures++;
        }
    }
}

}  // namespace

int main() {
    for (int i = 0; i < 4096; i++) {
        g_table[i] = {cosf(i * 6.2831853f / 4096.0f), sinf(i * 6.2831853f / 4096.0f)};
    }
    unsigned trial = 0;
    for (; trial < 20000 && g_failures < 20; trial++) {
        check_places(trial);
    }
    printf("test_place: %zu places, %d failures\n", sizeof kPlaces / sizeof kPlaces[0], g_failures);
    return g_failures != 0;
}
