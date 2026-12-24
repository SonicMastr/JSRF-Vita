// The walk of a skeleton's meshes at its keys with one call a bone (jet2/port/game/bone_walk.h) leaves what the game's
// DrawMeshTreeAtKeys leaves: every bone's matrix, the matrix stack and its top, the calls of the mesh functions in order
// and the matrix on top at each, and the cursor. Both walk equal random skeletons; the mesh functions change the current
// matrix and cut branches off the tree while it is walked. The game's walk and BlendAngles are its own text, written by
// test_bone_walk.py into a folder outside the repository; the matrix library is jet2/port/engine/MatrixStack.cpp.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <random>
#include <vector>

static unsigned long g_asks;
#define JET2_ASK(address) (g_asks++, __builtin_prefetch(address))
#include "../../game/walk_ahead.h"
#include "MUSASHI/MMatrix.hpp"

typedef unsigned int UINT;
struct D3DVECTOR {
    float x, y, z;
};
struct AngleTriple {
    short x, y, z;
};
struct KeyArrays {
    D3DVECTOR * translation;
    AngleTriple * rotation;
    D3DVECTOR * scale;
};
struct BoneKeys {
    DWORD channels;
    KeyArrays arrays;
};
struct AnimCursor {
    BoneKeys * keys;
    int from;
    int to;
    float t;
    int kind;
};
struct ProgressMatrix {
    float m[16];
};
struct ProgressMesh {
    void * entry;
    DWORD matrix;
    ProgressMatrix nodeMatrix;
    ProgressMesh * child;
    ProgressMesh * sibling;
};
struct Progress {
    ProgressMatrix * matrices;
};
enum { eANIMCHANNEL_TRANSLATION = 0x01, eANIMCHANNEL_SCALE = 0x04, eANIMCHANNEL_ROTATION = 0x10 };
static void (*g_meshDrawFuncs[1])(Progress *, ProgressMesh *);

namespace engine_under_test {
void LoadMatrix(float * m);
void StoreMatrix(float * out);
void PushMatrix();
void PopMatrix();
void SetTranslateTransformedCoord(float * v);
void TranslateTransformed(float * v);
void RotateCoord(int * angles, int order);
void ScaleCoord(float * v);
void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,
                    const float * scale);
}  // namespace engine_under_test
using engine_under_test::PopMatrix;
using engine_under_test::PushMatrix;
using engine_under_test::RotateCoord;
using engine_under_test::ScaleCoord;
using engine_under_test::SetTranslateTransformedCoord;
using engine_under_test::StoreMatrix;
using engine_under_test::TranslateTransformed;

// The engine's vSubScaleAdd (engine/MMath.cpp), the same for both walks: (v - u) * a + u.
static void vSubScaleAdd(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v, float a) {
    const float x = (v->x - u->x) * a + u->x;
    const float y = (v->y - u->y) * a + u->y;
    const float z = (v->z - u->z) * a + u->z;
    out->x = x;
    out->y = y;
    out->z = z;
}

#define max(a, b) (((a) > (b)) ? (a) : (b))   // windows.h's, which BlendAngles uses
#include "blend.inc"

namespace original {
#include "original.inc"
}

namespace patched {
void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,
                    const float * scale) {
    engine_under_test::jet2_push_bone(out, offset, translation, angles, scale);
}
#include "../../game/bone_walk.h"
}

// The matrix library's globals.
static float * g_head;
float * * g_lplpCurrentMatrix = &g_head;
static float g_stack[64][16];
float * g_lpMatrixStackBase = &g_stack[0][0];
float g_MMatrixScratchVectors[2][4];
extern float const g_fThrees[2] = {3.3333f, 0.3f};
static D3DVECTOR4 g_one = {1.0f, 1.0f, 1.0f, 1.0f};
D3DVECTOR4 * g_lpMMatrix1Vector = &g_one;
static float g_lookAt[16];
float * g_lpMMatrixLookAt = g_lookAt;
static MGLSINCOS g_table[4096];
MGLSINCOS * s_lpSinCosTable = g_table;
// for the port's sphere tests in MatrixStack.cpp, which this walk does not call
float g_someMin, g_someMax, g_viewVolume[4][2];
float vNorm(D3DVECTOR *) { return 0.0f; }

namespace {

struct Call {
    UINT mesh;
    float top[16];
    ptrdiff_t head;
};

struct World {
    std::vector<ProgressMesh> meshes;
    std::vector<int> actions;   // what the mesh function of each mesh does
    std::vector<BoneKeys> keys;
    std::vector<D3DVECTOR> translations, scales;
    std::vector<AngleTriple> rotations;
    std::vector<ProgressMatrix> matrices;
    AnimCursor cursor;
    std::vector<Call> log;
    std::mt19937 random;
};

World * g_world;

float any_float(std::mt19937 & random) {
    switch (random() % 16) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return 1.0f;
        default: break;
    }
    const float value = static_cast<float>(static_cast<int32_t>(random())) / 2147483648.0f;
    return value * (random() % 8 == 0 ? 0.001f : 20.0f);
}

short any_angle(std::mt19937 & random) {
    switch (random() % 6) {
        case 0: return 0;
        case 1: return static_cast<short>(random() % 32 - 16);
        default: return static_cast<short>(random());
    }
}

// Preorder, as Progress::BuildTree lays a tree out: a mesh, its child's subtree, then its sibling's.
void build_tree(World & world, size_t & used, size_t mesh, int depth) {
    std::mt19937 & random = world.random;
    ProgressMesh & here = world.meshes[mesh];
    here.child = nullptr;
    here.sibling = nullptr;
    if (used < world.meshes.size() && depth < 20 && random() % 3 != 0) {
        here.child = &world.meshes[used];
        build_tree(world, used, used++, depth + 1);
    }
    if (used < world.meshes.size() && random() % 2 != 0) {
        here.sibling = &world.meshes[used];
        build_tree(world, used, used++, depth);
    }
}

// The mesh function: notes the call, and may change the current matrix or cut a branch of the tree.
void mesh_function(Progress *, ProgressMesh * mesh) {
    World & world = *g_world;
    Call call;
    call.mesh = static_cast<UINT>(mesh - world.meshes.data());
    memcpy(call.top, g_head, 64);
    call.head = g_head - &g_stack[0][0];
    world.log.push_back(call);
    const int action = world.actions[call.mesh];
    if (action == 1) {
        for (int i = 0; i < 16; i++) g_head[i] += 0.5f;
    } else if (action == 2) {
        mesh->child = nullptr;
    } else if (action == 3) {
        mesh->sibling = nullptr;
    }
}

void build(World & world, unsigned seed) {
    world.random.seed(seed);
    std::mt19937 & random = world.random;
    const size_t bones = 1 + random() % 24;
    const size_t frames = 1 + random() % 4;
    world.meshes.assign(bones, ProgressMesh{});
    world.actions.assign(bones, 0);
    size_t used = 1;
    build_tree(world, used, 0, 0);
    world.matrices.assign(bones, ProgressMatrix{});
    for (size_t i = 0; i < bones; i++) {
        world.meshes[i].matrix = static_cast<DWORD>((i * 7 + seed) % bones);
        world.meshes[i].entry = random() % 3 ? &world : nullptr;
        for (float & value : world.meshes[i].nodeMatrix.m) value = any_float(random);
        for (float & value : world.matrices[i].m) value = any_float(random);
        world.actions[i] = random() % 8 < 4 ? static_cast<int>(random() % 4) : 0;
    }
    world.keys.assign(bones, BoneKeys{});
    world.translations.assign(bones * frames, D3DVECTOR{});
    world.scales.assign(bones * frames, D3DVECTOR{});
    world.rotations.assign(bones * frames, AngleTriple{});
    for (size_t i = 0; i < bones * frames; i++) {
        world.translations[i] = {any_float(random), any_float(random), any_float(random)};
        world.scales[i] = {any_float(random), any_float(random), any_float(random)};
        world.rotations[i] = {any_angle(random), any_angle(random), any_angle(random)};
    }
    for (size_t i = 0; i < bones; i++) {
        world.keys[i].channels = random() & 0x1F;
        world.keys[i].arrays = {&world.translations[i * frames], &world.rotations[i * frames], &world.scales[i * frames]};
    }
    const int from = static_cast<int>(random() % frames);
    const int to = random() % 8 == 0 ? from : static_cast<int>((from + 1) % frames);   // wraps to 0 at the end
    const float t = random() % 8 == 0 ? (random() % 2 ? 1.0f : 0.0f) : static_cast<float>(random() % 1000) / 1000.0f;
    world.cursor = {world.keys.data(), from, to, t, 0};
    world.log.clear();
    for (auto & level : g_stack)
        for (float & value : level) value = any_float(random);
    g_head = g_stack[1];
}

struct Result {
    std::vector<ProgressMatrix> matrices;
    std::vector<Call> log;
    std::vector<int> links;
    float stack[64][16];
    ptrdiff_t head, keys;
};

template <class Walk>
Result run(unsigned seed, Walk walk) {
    static World world;
    build(world, seed);
    g_world = &world;
    Progress drawer{world.matrices.data()};
    walk(&drawer, world.meshes.data(), &world.cursor);
    Result result;
    result.matrices = world.matrices;
    result.log = world.log;
    for (const ProgressMesh & mesh : world.meshes) {
        result.links.push_back(mesh.child ? static_cast<int>(mesh.child - world.meshes.data()) : -1);
        result.links.push_back(mesh.sibling ? static_cast<int>(mesh.sibling - world.meshes.data()) : -1);
    }
    memcpy(result.stack, g_stack, sizeof g_stack);
    result.head = g_head - &g_stack[0][0];
    result.keys = world.cursor.keys - world.keys.data();
    return result;
}

bool same(const Result & one, const Result & other) {
    if (one.head != other.head || one.keys != other.keys || one.links != other.links) return false;
    if (memcmp(one.stack, other.stack, sizeof one.stack) != 0) return false;
    if (one.matrices.size() != other.matrices.size() || one.log.size() != other.log.size()) return false;
    if (memcmp(one.matrices.data(), other.matrices.data(), one.matrices.size() * sizeof(ProgressMatrix)) != 0)
        return false;
    for (size_t i = 0; i < one.log.size(); i++) {
        const Call & a = one.log[i];
        const Call & b = other.log[i];
        if (a.mesh != b.mesh || a.head != b.head || memcmp(a.top, b.top, 64) != 0) return false;
    }
    return true;
}

}  // namespace

int main() {
    for (int i = 0; i < 4096; i++) {
        const double radians = i * (2.0 * 3.14159265358979323846 / 4096.0);
        g_table[i].sin = static_cast<float>(sin(radians));
        g_table[i].cos = static_cast<float>(cos(radians));
    }
    g_meshDrawFuncs[0] = mesh_function;
    unsigned long bones = 0, calls = 0;
    int failures = 0;
    for (unsigned seed = 0; seed < 20000; seed++) {
        const Result original = run(seed, original::DrawMeshTreeAtKeys);
        const Result patched = run(seed, patched::DrawMeshTreeAtKeys);
        bones += static_cast<unsigned long>(original.keys);
        calls += original.log.size();
        if (!same(original, patched) && failures++ < 10) printf("skeleton %u differs\n", seed);
    }
    printf("bone walk: %lu bones, %lu mesh calls compared, %d skeletons differ, %lu asks\n", bones, calls, failures,
           g_asks);
    return failures != 0 || g_asks == 0;
}
