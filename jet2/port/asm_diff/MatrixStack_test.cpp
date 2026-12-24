// MUSASHI/MatrixStack.asm (converted by masm_to_gas.py) against jet2/port/engine/MatrixStack.cpp.
//
// Each trial builds a random world (the matrix stack, the look-at matrix, the scratch cells and an arena of
// vectors), runs the original, puts the world back, runs the C++ and compares every byte of what the two left.
#include "asm_diff.h"

#include "MUSASHI/MMatrix.hpp"
#include "MUSASHI/MMath.hpp"

#define FASTCALL __attribute__((fastcall))

// What the port's own sphere tests in engine/MatrixStack.cpp take from other units (no assembly has a twin of them).
float g_someMin;
float g_someMax;
float g_viewVolume[4][2];
float __fastcall vNorm(D3DVECTOR *) { return 0.0f; }

extern "C" {
void orig_IdentityMatrix();
void FASTCALL orig_LoadMatrix(float * m);
void FASTCALL orig_StoreMatrix(float * out);
float * orig_GetCurrentMatrixPointer();
void FASTCALL orig_PushMatrix();
void orig_PushIdentityMatrix();
void FASTCALL orig_PopMatrix();
void orig_SetTranslateTransformed(float x, float y, float z);
void FASTCALL orig_SetTranslateTransformedCoord(float * v);
void FASTCALL orig_TranslateTransformed(float * v);
void FASTCALL orig_TransformVertex(float * out, float * v);
void FASTCALL orig_TransformVertices(MGLTRANSFORMVERTICES * srcDst, DWORD n);
void FASTCALL orig_TransformNormal(float * out, float * v);
void FASTCALL orig_RotateCoord(int * angles, int order);
void FASTCALL orig_Rotate(MGLROTATE * rotation);
void FASTCALL orig_MultiMatrix(float * m);
void FASTCALL orig_MultiMatrixReverse(float * m);
void FASTCALL orig_LookAt(float * from, float * to, int angle);
void orig_Scale(float x, float y, float z);
void FASTCALL orig_ScaleCoord(float * v);
void orig_ProportionalScale(float a);
void FASTCALL orig_RotateX(int angle);
void FASTCALL orig_RotateY(int angle);
void FASTCALL orig_RotateZ(int angle);
void orig_IdentityRotate();
void FASTCALL orig_GetTranslate(float * out);
void FASTCALL orig_SetTranslate(float * v);
void orig_InverseMatrix();
void orig_TransposeMatrix();
void orig_TranslateX(float a);
void orig_TranslateY(float a);
void orig_TranslateZ(float a);
}

namespace engine_under_test {
void IdentityMatrix();
void __fastcall LoadMatrix(float * m);
void __fastcall StoreMatrix(float * out);
float * GetCurrentMatrixPointer();
void __fastcall PushMatrix();
void PushIdentityMatrix();
void __fastcall PopMatrix();
void SetTranslateTransformed(float x, float y, float z);
void __fastcall SetTranslateTransformedCoord(float * v);
void __fastcall TranslateTransformed(float * v);
void __fastcall TransformVertex(float * out, float * v);
void __fastcall TransformVertices(MGLTRANSFORMVERTICES * srcDst, DWORD n);
void __fastcall TransformNormal(float * out, float * v);
void __fastcall RotateCoord(int * angles, int order_MAYBE);
void __fastcall Rotate(MGLROTATE * rotation);
void __fastcall MultiMatrix(float * m);
void __fastcall MultiMatrixReverse(float * m);
void __fastcall LookAt(float * from, float * to, int angle);
void Scale(float x, float y, float z);
void __fastcall ScaleCoord(float * v);
void ProportionalScale(float a);
void __fastcall RotateX(int angle);
void __fastcall RotateY(int angle);
void __fastcall RotateZ(int angle);
void IdentityRotate();
void __fastcall GetTranslate(float * out);
void __fastcall SetTranslate(float * v);
void InverseMatrix();
void TransposeMatrix();
void TranslateX(float a);
void TranslateY(float a);
void TranslateZ(float a);
// The port's own: one bone's matrix from its parent's, the calls above in one.
void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,
                    const float * scale);
}

namespace mine = engine_under_test;

// The library's globals. The assembly's XORPS and MOVAPS need their operands on 16-byte boundaries.
constexpr int STACK_MATRICES = 8;
constexpr int ARENA_FLOATS = 2048;

struct World {
    alignas(16) float stack[STACK_MATRICES * 16];
    alignas(16) float lookAt[16];
    alignas(16) float arena[ARENA_FLOATS];
    float scratch[2][4];
    float * head;
};

static World g_world;
static float * g_head;
float * * g_lplpCurrentMatrix = &g_head;
float * g_lpMatrixStackBase = g_world.stack;
float g_MMatrixScratchVectors[2][4];
extern float const g_fThrees[2] = {3.3333f, 0.3f};
alignas(16) extern uint32_t const g_fNegZeros[4] = {0x80000000u, 0x80000000u, 0x80000000u, 0x80000000u};
alignas(16) static D3DVECTOR4 g_one = {1.0f, 1.0f, 1.0f, 1.0f};
D3DVECTOR4 * g_lpMMatrix1Vector = &g_one;
float * g_lpMMatrixLookAt = g_world.lookAt;
static MGLSINCOS g_table[4096];
MGLSINCOS * s_lpSinCosTable = g_table;

using namespace asm_diff;

static void capture(World & into) {
    memcpy(g_world.scratch, g_MMatrixScratchVectors, sizeof g_world.scratch);
    g_world.head = g_head;
    memcpy(&into, &g_world, sizeof(World));
}

static void restore(const World & from) {
    memcpy(&g_world, &from, sizeof(World));
    memcpy(g_MMatrixScratchVectors, from.scratch, sizeof from.scratch);
    g_head = from.head;
}

// Runs both on the same world and compares everything either may have written.
template <class Original, class Rewritten>
static void compare(const char * what, int trial, Original original, Rewritten rewritten) {
    static World before, after_original, after_rewritten;
    capture(before);
    original();
    capture(after_original);
    restore(before);
    rewritten();
    capture(after_rewritten);
    for (int i = 0; i < STACK_MATRICES; i++)
        expect_same(what, after_original.stack + i * 16, after_rewritten.stack + i * 16, 64, trial);
    expect_same(what, after_original.lookAt, after_rewritten.lookAt, sizeof after_original.lookAt, trial);
    expect_same(what, after_original.scratch, after_rewritten.scratch, sizeof after_original.scratch, trial);
    for (int i = 0; i < ARENA_FLOATS; i += 8)
        expect_same(what, after_original.arena + i, after_rewritten.arena + i, 32, trial);
    expect_same(what, &after_original.head, &after_rewritten.head, sizeof after_original.head, trial);
}

// Mostly ordinary values, with some zeros, ones and tiny ones.
static float random_value() {
    switch (next_bits() % 16) {
        case 0: return 0.0f;
        case 1: return -0.0f;
        case 2: return 1.0f;
        case 3: return next_float(1e-3f);
        default: return next_float(10.0f);
    }
}

static void random_values(float * out, int count) {
    for (int i = 0; i < count; i++) out[i] = random_value();
}

// A float whose FLD quiets it: a signalling NaN.
static float signalling_nan() {
    const uint32_t bits = 0x7F800001u | (next_bits() & 0x803FFFFFu);
    float value;
    memcpy(&value, &bits, 4);
    return value;
}

static int random_angle() {
    switch (next_bits() % 8) {
        case 0: return 0;
        case 1: return (int)(next_bits() % 32) - 16;   // non-zero angles that select entry 0 or 4095
        case 2: return (int)(next_bits() % 8) * 0x4000 - 0x10000;
        case 3: return (int)next_bits();
        default: return (int)(next_bits() % 0x20000) - 0x10000;
    }
}

// The top of the stack is matrix 3, 4 or 5, so that the matrices around it and the bottom (scratch) exist.
static void random_world() {
    random_values(g_world.stack, STACK_MATRICES * 16);
    random_values(g_world.lookAt, 16);
    random_values(g_world.arena, ARENA_FLOATS);
    random_values(&g_MMatrixScratchVectors[0][0], 8);
    g_head = g_world.stack + 16 * (3 + next_bits() % 3);
}

// A matrix argument: elsewhere (aligned or not), the current matrix, or one overlapping it.
static float * matrix_argument() {
    switch (next_bits() % 8) {
        case 0: return g_head;
        case 1: return g_head - 4;
        case 2: return g_head + 4;
        case 3: return g_head - 16;
        case 4: return g_head + 1 + next_bits() % 3;
        case 5: return g_world.arena + 1 + next_bits() % 3;
        default: return g_world.arena;
    }
}

// A vector argument: in the arena, or somewhere in the current matrix.
static float * vector_argument(int slot) {
    if (next_bits() % 5 == 0) return g_head + next_bits() % 13;
    return g_world.arena + 16 * slot + next_bits() % 4;
}

static void test_copies_and_stack(int trial) {
    random_world();
    compare("IdentityMatrix", trial, [] { orig_IdentityMatrix(); }, [] { mine::IdentityMatrix(); });
    random_world();
    float * m = matrix_argument();
    compare("LoadMatrix", trial, [=] { orig_LoadMatrix(m); }, [=] { mine::LoadMatrix(m); });
    random_world();
    float * out = matrix_argument();
    compare("StoreMatrix", trial, [=] { orig_StoreMatrix(out); }, [=] { mine::StoreMatrix(out); });
    random_world();
    float ** result = (float **)g_world.arena;
    compare("GetCurrentMatrixPointer", trial, [=] { *result = orig_GetCurrentMatrixPointer(); },
            [=] { *result = mine::GetCurrentMatrixPointer(); });
    random_world();
    compare("PushMatrix", trial, [] { orig_PushMatrix(); }, [] { mine::PushMatrix(); });
    compare("PushIdentityMatrix", trial, [] { orig_PushIdentityMatrix(); }, [] { mine::PushIdentityMatrix(); });
    compare("PopMatrix", trial, [] { orig_PopMatrix(); }, [] { mine::PopMatrix(); });
    random_world();
    compare("IdentityRotate", trial, [] { orig_IdentityRotate(); }, [] { mine::IdentityRotate(); });
    random_world();
    compare("TransposeMatrix", trial, [] { orig_TransposeMatrix(); }, [] { mine::TransposeMatrix(); });
}

static void test_translations(int trial) {
    random_world();
    const float x = random_value(), y = random_value(), z = random_value();
    compare("SetTranslateTransformed", trial, [=] { orig_SetTranslateTransformed(x, y, z); },
            [=] { mine::SetTranslateTransformed(x, y, z); });
    random_world();
    float * v = vector_argument(0);
    compare("SetTranslateTransformedCoord", trial, [=] { orig_SetTranslateTransformedCoord(v); },
            [=] { mine::SetTranslateTransformedCoord(v); });
    random_world();
    v = vector_argument(0);
    compare("TranslateTransformed", trial, [=] { orig_TranslateTransformed(v); },
            [=] { mine::TranslateTransformed(v); });
    random_world();
    compare("TranslateX", trial, [=] { orig_TranslateX(x); }, [=] { mine::TranslateX(x); });
    compare("TranslateY", trial, [=] { orig_TranslateY(y); }, [=] { mine::TranslateY(y); });
    compare("TranslateZ", trial, [=] { orig_TranslateZ(z); }, [=] { mine::TranslateZ(z); });

    random_world();
    if (next_bits() % 4 == 0) g_head[12] = signalling_nan();
    float * out = vector_argument(1);
    if (next_bits() % 5 == 0) out = g_head + 11 + next_bits() % 3;
    compare("GetTranslate", trial, [=] { orig_GetTranslate(out); }, [=] { mine::GetTranslate(out); });
    random_world();
    v = next_bits() % 5 == 0 ? nullptr : vector_argument(0);
    if (v != nullptr && next_bits() % 4 == 0) v[0] = signalling_nan();
    compare("SetTranslate", trial, [=] { orig_SetTranslate(v); }, [=] { mine::SetTranslate(v); });
}

static void test_transforms(int trial) {
    random_world();
    float * v = next_bits() % 5 == 0 ? nullptr : vector_argument(0);
    float * out = vector_argument(1);
    if (v != nullptr && next_bits() % 4 == 0) out = v + (int)(next_bits() % 3) - (next_bits() % 2);
    compare("TransformVertex", trial, [=] { orig_TransformVertex(out, v); },
            [=] { mine::TransformVertex(out, v); });

    random_world();
    float * normal = vector_argument(0);
    out = next_bits() % 4 == 0 ? normal + next_bits() % 3 : vector_argument(1);
    compare("TransformNormal", trial, [=] { orig_TransformNormal(out, normal); },
            [=] { mine::TransformNormal(out, normal); });

    random_world();
    static const DWORD counts[] = {1, 2, 3, 7, 40};
    const DWORD n = counts[next_bits() % 5];
    const bool in_place = next_bits() % 4 == 0;
    const uintptr_t src_stride = in_place ? 16 : 4 * (3 + next_bits() % 6);
    const uintptr_t dst_stride = in_place ? 16 : 16 * (1 + next_bits() % 3);
    MGLTRANSFORMVERTICES job;
    job.m_lpfDst = g_world.arena + 1024;
    job.m_lpfSrc = in_place ? g_world.arena + 1024 : g_world.arena + next_bits() % 4;
    if (next_bits() % 8 == 0) job.m_lpfDst = g_world.stack + 16;   // over the matrices, the current one included
    if (job.m_lpfDst == g_world.stack + 16 && n > 7) job.m_lpfDst = g_world.arena + 1024;
    job.m_lpfDstStrideBytes = (float *)dst_stride;
    job.m_lpfSrcStrideBytes = (float *)src_stride;
    MGLTRANSFORMVERTICES * jobs = &job;
    compare("TransformVertices", trial, [=] { orig_TransformVertices(jobs, n); },
            [=] { mine::TransformVertices(jobs, n); });
}

static void test_rotations(int trial) {
    random_world();
    int angle = random_angle();
    compare("RotateX", trial, [=] { orig_RotateX(angle); }, [=] { mine::RotateX(angle); });
    compare("RotateY", trial, [=] { orig_RotateY(angle); }, [=] { mine::RotateY(angle); });
    compare("RotateZ", trial, [=] { orig_RotateZ(angle); }, [=] { mine::RotateZ(angle); });

    random_world();
    int * angles = (int *)(g_world.arena + next_bits() % 4);
    for (int i = 0; i < 3; i++) angles[i] = random_angle();
    compare("RotateCoord", trial, [=] { orig_RotateCoord(angles, 0); }, [=] { mine::RotateCoord(angles, 0); });

    random_world();
    float * place = next_bits() % 8 == 0 ? g_world.stack + next_bits() % 13 : g_world.arena + next_bits() % 4;
    MGLROTATE * rotation = (MGLROTATE *)place;
    random_values(rotation->axis, 3);
    rotation->angle = random_angle();
    compare("Rotate", trial, [=] { orig_Rotate(rotation); }, [=] { mine::Rotate(rotation); });
}

static void test_products(int trial) {
    random_world();
    float * m = matrix_argument();
    compare("MultiMatrix", trial, [=] { orig_MultiMatrix(m); }, [=] { mine::MultiMatrix(m); });
    random_world();
    m = matrix_argument();
    compare("MultiMatrixReverse", trial, [=] { orig_MultiMatrixReverse(m); },
            [=] { mine::MultiMatrixReverse(m); });
}

static int g_look_at_short = 0, g_look_at_long = 0;

static void test_look_at(int trial) {
    random_world();
    float * from = vector_argument(0);
    if (next_bits() % 8 == 0) from = g_head + 12;   // the translation itself
    float * to = vector_argument(1);
    switch (next_bits() % 6) {
        case 0:   // horizontal distance under 0.3: the other order of the two turns
            to[0] = from[0] + next_float(0.2f);
            to[2] = from[2] + next_float(0.2f);
            break;
        case 1:   // straight up or down
            to[0] = from[0];
            to[2] = from[2];
            break;
        case 2:   // the same point
            if (next_bits() % 4 == 0) to = from;
            break;
        case 3:   // around the threshold
            to[0] = from[0] + next_float(0.45f);
            to[2] = from[2] + next_float(0.45f);
            break;
        default:
            break;
    }
    const float dx = to[0] - from[0], dz = to[2] - from[2];
    if (dx * dx + dz * dz < 0.09f) g_look_at_short++;
    else g_look_at_long++;
    const int angle = random_angle();
    compare("LookAt", trial, [=] { orig_LookAt(from, to, angle); }, [=] { mine::LookAt(from, to, angle); });
}

static void test_scales_and_inverse(int trial) {
    random_world();
    const float x = random_value(), y = random_value(), z = random_value();
    compare("Scale", trial, [=] { orig_Scale(x, y, z); }, [=] { mine::Scale(x, y, z); });
    random_world();
    float * v = vector_argument(0);
    compare("ScaleCoord", trial, [=] { orig_ScaleCoord(v); }, [=] { mine::ScaleCoord(v); });
    random_world();
    compare("ProportionalScale", trial, [=] { orig_ProportionalScale(x); }, [=] { mine::ProportionalScale(x); });

    random_world();
    switch (next_bits() % 8) {
        case 0: memset(g_head, 0, 64); break;                  // every pivot zero
        case 1: memset(g_head + 4 * (next_bits() % 3), 0, 16); break;   // one zero row
        case 2: orig_IdentityMatrix(); break;
        case 3: g_head[0] = 0.0f; break;                       // the first pivot zero
        default: break;
    }
    compare("InverseMatrix", trial, [] { orig_InverseMatrix(); }, [] { mine::InverseMatrix(); });
}

// jet2_push_bone is the walk's calls on a skeleton in one (jet2/port/game/bone_walk.h): the same calls of the
// assembly, each step there or not.
static void test_bones(int trial) {
    random_world();
    float * offset = g_world.arena + next_bits() % 4;
    float * out = g_world.arena + 64 + next_bits() % 4;
    float * translation = next_bits() % 4 ? g_world.arena + 128 + next_bits() % 4 : nullptr;
    float * scale = next_bits() % 4 ? g_world.arena + 192 + next_bits() % 4 : nullptr;
    int * angles = nullptr;
    if (next_bits() % 4) {
        angles = (int *)(g_world.arena + 256);
        for (int i = 0; i < 3; i++) angles[i] = random_angle();
    }
    compare("jet2_push_bone", trial,
            [=] {
                orig_PushMatrix();
                orig_SetTranslateTransformedCoord(offset);
                if (translation) orig_SetTranslateTransformedCoord(translation);
                if (angles) orig_RotateCoord(angles, 0);
                if (scale) orig_ScaleCoord(scale);
                orig_TranslateTransformed(offset);
                orig_StoreMatrix(out);
            },
            [=] { mine::jet2_push_bone(out, offset, translation, angles, scale); });
}

int main() {
    for (int i = 0; i < 4096; i++) {
        const double radians = i * (2.0 * 3.14159265358979323846 / 4096.0);
        g_table[i].sin = (float)sin(radians);
        g_table[i].cos = (float)cos(radians);
    }
    for (int trial = 0; trial < 20000; trial++) {
        test_copies_and_stack(trial);
        test_translations(trial);
        test_transforms(trial);
        test_rotations(trial);
        test_products(trial);
        test_look_at(trial);
        test_scales_and_inverse(trial);
        test_bones(trial);
    }
    printf("LookAt: %d short and %d long horizontal distances\n", g_look_at_short, g_look_at_long);
    return finish("MatrixStack");
}
