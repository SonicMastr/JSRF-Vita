// The walks' matrices and sphere tests in registers (jet2/port/game/place_walks.h, place_patches.py) beside the game's
// statements. Every patched place runs as the game's statements and as the port's on equal random matrix stacks and
// items and must leave the same stack up to its top and the same stored matrices; TestModelVisible and IsMeshVisible,
// the game's and the port's, must answer the same; a pickup must be
// passed by exactly when GetFadeInView would turn it down; and the NEON sphere test must answer as the scalar one for
// any values. The game's texts are written by test_place.py into a folder outside the repository; the matrix library
// is jet2/port/engine/MatrixStack.cpp with its NEON paths over the shim.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <random>

#include "MUSASHI/MMath.hpp"
#include "view_volume.h"
#include "view_volume_neon.h"

typedef unsigned int UINT;
typedef int BOOL;
#define TRUE 1
#define FALSE 0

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
void TransformVertex(float * out, float * v);
void TransformNormal(float * out, float * v);
void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,
                      const int * third, const float * scale, float * store);
void jet2_billboard_bone(float * out, const float * v);
unsigned jet2_node_visible(const float * translation, const float * centre, float radius, int scaled);
unsigned jet2_transformed_visible(const float * sphere, float * z);
unsigned jet2_translated_visible(const float * translation, float radius, float * z);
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
float g_someMin, g_someMax, g_viewVolume[4][2];
static float g_cell;
float vNorm(D3DVECTOR * v) {
    g_cell = sqrtf(v->x * v->x + v->y * v->y + v->z * v->z);
    return g_cell;
}

// engine.h's estimates, which only LookAt and InverseMatrix use (not run here).
float32x2_t vrecpe_f32(float32x2_t) { abort(); }
float32x2_t vmul_f32(float32x2_t, float32x2_t) { abort(); }
float32x2_t vrecps_f32(float32x2_t, float32x2_t) { abort(); }
float32x2_t vrsqrte_f32(float32x2_t) { abort(); }
float32x2_t vrsqrts_f32(float32x2_t, float32x2_t) { abort(); }
float vget_lane_f32(float32x2_t, int) { abort(); }

static float g_draw_scale = 1.0f;
static float DrawScale() { return g_draw_scale; }
static float FAbs(float x) { return fabsf(x); }

struct GameGL {
    unsigned SphereVisibility(D3DVECTOR4 * sphere) {
        return engine::sphere_visibility(*sphere, g_viewVolume, g_someMin, g_someMax);
    }
};
static GameGL g_gameGL;
static GameGL * g_pMGameGLInterface = &g_gameGL;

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

// IsMeshVisible's job answers: none here.
struct Jet2MeshAnswer {
    int visible;
    bool boxed;
};
static struct {
    DWORD flags;
    bool check;
} jet2_known_meshes;
static const Jet2MeshAnswer * jet2_known_mesh(ProgressMesh *, int) { return nullptr; }
static void jet2_list_mesh_differs() {}

namespace game_way {
#include "model_game.inc"
#include "mesh_game.inc"
}
namespace port_way {
#include "model_port.inc"
#include "mesh_port.inc"
}

struct CActBase {
    int GetFadeInView(float * out);
};
#include "fade.inc"

struct Pickups {
    Item * allocatedPickups;
    bool passed(unsigned i) {
        do {
#include "passed.inc"
            return false;
        } while (false);
        return true;
    }
};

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

void random_view() {
    fill(&g_viewVolume[0][0], 8);
    for (auto & side : g_viewVolume) {
        side[0] = 0.5f + fabsf(side[0]) / 20.0f;   // secant
        side[1] = (g_random() % 2 ? 1.0f : -1.0f) * fabsf(side[1]) / 30.0f;
    }
    g_someMin = fabsf(any_float()) / 10.0f;
    g_someMax = 20.0f + fabsf(any_float()) * 30.0f;
    g_draw_scale = g_random() % 3 == 0 ? 0.01f + fabsf(any_float()) / 100.0f : 1.0f;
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
            (walk.*kPlaces[n][way])();
            after[way].take();
            results[way] = run;
        }
        if (!after[0].same(after[1]) || memcmp(&results[0], &results[1], sizeof run) != 0) {
            printf("test_place: place %zu differs, trial %u\n", n, trial);
            g_failures++;
        }
    }
}

int g_meshes[2], g_models[4];

void check_tests(unsigned trial) {
    static World world;
    random_world(world);
    random_view();
    start_stack();
    ProgressMesh & mesh = world.meshes[0];
    mesh.sphere.w = g_random() % 4 == 0 ? 0.0f : fabsf(any_float()) / 4.0f;
    Progress model = {g_random() % 2 ? &world.meshes[1] : nullptr, world.meshes, world.matrices};
    float depth[2];
    int visible[2];
    int meshed[2];
    float cell[2];
    const DWORD flags = 0x08 | (g_random() % 2 ? 0x80 : 0);
    Stack before, after[2];
    before.take();
    for (int way = 0; way < 2; way++) {
        memcpy(g_stack, before.cells, sizeof g_stack);
        g_head = &g_stack[before.head][0];
        depth[way] = -123.0f;
        visible[way] = way ? port_way::TestModelVisible(&model, &depth[way])
                           : game_way::TestModelVisible(&model, &depth[way]);
        g_cell = -123.0f;
        meshed[way] = way ? port_way::IsMeshVisible(flags, &mesh) : game_way::IsMeshVisible(flags, &mesh);
        cell[way] = g_cell;
        after[way].take();
    }
    g_meshes[meshed[0] != 0]++;
    g_models[visible[0] & 3]++;
    if (visible[0] != visible[1] || memcmp(&depth[0], &depth[1], 4) != 0 || meshed[0] != meshed[1] ||
        memcmp(&cell[0], &cell[1], 4) != 0 || !after[0].same(after[1])) {
        printf("test_place: visibility differs, trial %u: %d %d, %d %d\n", trial, visible[0], visible[1], meshed[0],
               meshed[1]);
        g_failures++;
    }
}

int g_passed, g_drawn;

void check_pickup(unsigned trial) {
    static Item pickups[1];
    random_item(pickups[0]);
    random_view();
    start_stack();
    if (g_random() % 2) {   // some of them far off, some close ahead
        for (int c = 0; c < 16; c++) g_head[c] = (c % 5 == 0) ? 1.0f : 0.0f;
        pickups[0].position.x = any_float() / 4.0f;
        pickups[0].position.y = any_float() / 4.0f;
        pickups[0].position.z = fabsf(any_float()) * 20.0f;
    }
    Stack before;
    before.take();
    Pickups list = {pickups};
    const bool passed = list.passed(0);
    PushMatrix();
    SetTranslateTransformedCoord(&pickups[0].position.x);
    Scale(pickups[0].scale, pickups[0].scale, pickups[0].scale);
    CActBase act;
    float alpha = 0.0f;
    const int seen = act.GetFadeInView(&alpha);
    PopMatrix();
    (seen ? g_drawn : g_passed)++;
    if (passed != !seen) {
        printf("test_place: pickup passed %d, drawn %d, trial %u\n", passed, seen, trial);
        g_failures++;
    }
}

float special_float() {
    switch (g_random() % 14) {
        case 0: return INFINITY;
        case 1: return -INFINITY;
        case 2: return NAN;
        default: return any_float();
    }
}

int g_codes[3];

void check_sphere(unsigned trial) {
    random_view();
    D3DVECTOR4 sphere = {special_float(), special_float(), special_float(), special_float()};
    if (g_random() % 3 == 0) {   // ordinary spheres about the volume
        sphere.x /= 4.0f;
        sphere.y /= 4.0f;
        sphere.z = fabsf(sphere.z) * 2.0f;
        sphere.w = fabsf(sphere.w) / 8.0f;
    }
    const int edge = g_random() % 16;
    if (edge < 4) {   // exactly on a side: coordinate = z * slope, radius 0
        sphere.z = 5.0f + fabsf(any_float());
        sphere.w = 0.0f;
        const float limit = sphere.z * g_viewVolume[edge][1];
        if (edge == 0 || edge == 3) {
            sphere.y = limit;
            sphere.x = 0.0f;
        } else {
            sphere.x = limit;
            sphere.y = 0.0f;
        }
    } else if (edge == 4) {
        sphere.z = g_someMin + sphere.w;
    } else if (edge == 5) {
        sphere.z = g_someMin - sphere.w;
    } else if (edge == 6) {
        sphere.z = g_someMax + sphere.w;
    }
    const unsigned scalar = engine::sphere_visibility(sphere, g_viewVolume, g_someMin, g_someMax);
    const unsigned neon = engine::sphere_visibility_neon(vld1q_f32(&sphere.x), g_viewVolume, &g_someMin, &g_someMax);
    g_codes[scalar]++;
    if (scalar != neon) {
        printf("test_place: sphere (%g %g %g %g) %u, NEON %u, trial %u\n", sphere.x, sphere.y, sphere.z, sphere.w,
               scalar, neon, trial);
        g_failures++;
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
        check_tests(trial);
        check_pickup(trial);
    }
    for (trial = 0; trial < 1000000 && g_failures < 20; trial++) check_sphere(trial);
    printf("test_place: meshes %d hidden %d seen, models %d %d %d %d\n", g_meshes[0], g_meshes[1], g_models[0],
           g_models[1], g_models[2], g_models[3]);
    printf("test_place: %zu places, pickups %d passed %d drawn, spheres %d out %d in %d near, %d failures\n",
           sizeof kPlaces / sizeof kPlaces[0], g_passed, g_drawn, g_codes[0], g_codes[1], g_codes[2], g_failures);
    return g_failures != 0 || g_meshes[0] == 0 || g_meshes[1] == 0 || g_models[0] == 0 || g_models[3] == 0 || g_passed == 0 || g_drawn == 0 || g_codes[1] == 0 || g_codes[2] == 0;
}
