// The matrix stack's two forms beside each other: engine/MatrixStack.cpp as the Vita runs it, its NEON sums over the
// shim, and as a PC compiles it, with SSE. asm_diff's MatrixStack test holds the SSE form to the game's assembly bit for
// bit, so what is equal to it here is equal to the assembly. run.sh compiles the unit twice, each in its own namespace,
// and each trial runs one function of both on the same random matrices and compares everything it may write.
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <xmmintrin.h>

#include <functional>
#include <random>

#include "MUSASHI/MMath.hpp"
#include "arm_neon.h"

#define MATRIX_FUNCTIONS                                                                                          \
    void SetTranslateTransformed(float x, float y, float z);                                                      \
    void SetTranslateTransformedCoord(float * v);                                                                 \
    void TranslateTransformed(float * v);                                                                         \
    void TransformVertex(float * out, float * v);                                                                 \
    void TransformVertices(MGLTRANSFORMVERTICES * srcDst, DWORD n);                                               \
    void TransformNormal(float * out, float * v);                                                                 \
    void RotateX(int angle);                                                                                      \
    void RotateY(int angle);                                                                                      \
    void RotateZ(int angle);                                                                                      \
    void RotateCoord(int * angles, int order);                                                                    \
    void Rotate(MGLROTATE * rotation);                                                                            \
    void MultiMatrix(float * m);                                                                                  \
    void MultiMatrixReverse(float * m);                                                                           \
    void LookAt(float * from, float * to, int angle);                                                             \
    void Scale(float x, float y, float z);                                                                        \
    void ScaleCoord(float * v);                                                                                   \
    void ProportionalScale(float a);                                                                              \
    void InverseMatrix();                                                                                         \
    void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,   \
                          const int * third, const float * scale, float * store);                                 \
    void jet2_push_bone(float * out, const float * offset, const float * translation, const int * angles,         \
                        const float * scale);                                                                     \
    void jet2_billboard_bone(float * out, const float * v);                                                       \
    unsigned jet2_node_visible(const float * translation, const float * centre, float radius, int scaled);        \
    unsigned jet2_transformed_visible(const float * sphere, float * z);                                           \
    unsigned jet2_translated_visible(const float * translation, float radius, float * z);
namespace sse_form { MATRIX_FUNCTIONS }
namespace neon_form { MATRIX_FUNCTIONS }

// Everything a function may write, and the vectors it reads.
struct World {
    float stack[8][16];
    float look_at[16];
    float scratch[2][4];
    float in[32];
    float out[32];
    int angles[9];
    unsigned answer;
    int top;
};
static World g_world;

// The matrix library's globals.
static float * g_head;
float * * g_lplpCurrentMatrix = &g_head;
float * g_lpMatrixStackBase = &g_world.stack[0][0];
float g_MMatrixScratchVectors[2][4];
extern float const g_fThrees[2] = {3.3333f, 0.3f};
static D3DVECTOR4 g_one = {1.0f, 1.0f, 1.0f, 1.0f};
D3DVECTOR4 * g_lpMMatrix1Vector = &g_one;
float * g_lpMMatrixLookAt = g_world.look_at;
static MGLSINCOS g_table[4096];
MGLSINCOS * s_lpSinCosTable = g_table;
float g_someMin = 1.0f, g_someMax = 500.0f, g_viewVolume[4][2] = {{0.8f, 0.6f}, {-0.8f, 0.6f}, {0.8f, 0.6f}, {-0.8f, 0.6f}};
float vNorm(D3DVECTOR * v) { return sqrtf(v->x * v->x + v->y * v->y + v->z * v->z); }

// The estimates of engine.h's NEON branch give the SSE instruction's here (the refining step is a factor of 1), so that
// InverseMatrix and LookAt can be compared too.
static float32x2_t both(float x) { return {{x, x}}; }
float32x2_t vrecpe_f32(float32x2_t v) { return both(_mm_cvtss_f32(_mm_rcp_ss(_mm_set_ss(v.lane[0])))); }
float32x2_t vrecps_f32(float32x2_t, float32x2_t) { return both(1.0f); }
float32x2_t vrsqrte_f32(float32x2_t v) { return both(_mm_cvtss_f32(_mm_rsqrt_ss(_mm_set_ss(v.lane[0])))); }
float32x2_t vrsqrts_f32(float32x2_t, float32x2_t) { return both(1.0f); }
float32x2_t vmul_f32(float32x2_t a, float32x2_t b) { return {{a.lane[0] * b.lane[0], a.lane[1] * b.lane[1]}}; }
float vget_lane_f32(float32x2_t v, int i) { return v.lane[i]; }

static std::mt19937 g_random(74);
static float number(float size) { return std::uniform_real_distribution<float>(-size, size)(g_random); }
static int angle() { return g_random() % 8 == 0 ? 0 : (int)(g_random() % 0x20000) - 0x10000; }

static World random_world() {
    World w;
    memset(&w, 0, sizeof w);
    for (auto & matrix : w.stack) {
        for (int i = 0; i < 16; i++) matrix[i] = number(i < 12 ? 2.0f : 300.0f);
    }
    for (float & x : w.look_at) x = number(1.0f);
    for (float & x : w.in) x = number(g_random() % 2 ? 2.0f : 200.0f);
    for (int & x : w.angles) x = angle();
    w.top = 1 + g_random() % 5;   // room for a push, and the bottom matrix for Rotate's scratch
    return w;
}

static World run(const World & start, const std::function<void(World &)> & call) {
    g_world = start;
    g_head = g_world.stack[start.top];
    memset(g_MMatrixScratchVectors, 0, sizeof g_MMatrixScratchVectors);
    call(g_world);
    World end = g_world;
    end.top = (int)((g_head - &g_world.stack[0][0]) / 16);
    memcpy(end.scratch, g_MMatrixScratchVectors, sizeof end.scratch);
    return end;
}

struct Case {
    const char * name;
    std::function<void(World &)> sse, neon;
};
#define CASE(name, ...) \
    {name, [](World & w) { using namespace sse_form; (void)w; __VA_ARGS__; }, \
     [](World & w) { using namespace neon_form; (void)w; __VA_ARGS__; }}

static const Case kCases[] = {
    CASE("SetTranslateTransformed", SetTranslateTransformed(w.in[0], w.in[1], w.in[2])),
    CASE("SetTranslateTransformedCoord", SetTranslateTransformedCoord(w.in)),
    CASE("SetTranslateTransformedCoord of its own translation", SetTranslateTransformedCoord(g_head + 12)),
    CASE("TranslateTransformed", TranslateTransformed(w.in + 1)),
    CASE("TransformVertex", TransformVertex(w.out, w.in + 3)),
    CASE("TransformVertex in place", TransformVertex(w.in + 3, w.in + 3)),
    CASE("TransformVertices", MGLTRANSFORMVERTICES t = {w.out, w.in, (float *)16, (float *)12}; TransformVertices(&t, 7)),
    CASE("TransformNormal", TransformNormal(w.out, w.in + 2)),
    CASE("RotateX", RotateX(w.angles[0])),
    CASE("RotateY", RotateY(w.angles[0])),
    CASE("RotateZ", RotateZ(w.angles[0])),
    CASE("RotateCoord", RotateCoord(w.angles, 0)),
    CASE("Rotate", MGLROTATE r; memcpy(r.axis, w.in, 16); r.angle = w.angles[0]; Rotate(&r)),
    CASE("Rotate at the bottom of the stack", MGLROTATE r; memcpy(r.axis, w.in, 16); r.angle = w.angles[0];
         g_head = w.stack[0]; Rotate(&r)),
    CASE("MultiMatrix", MultiMatrix(w.in)),
    CASE("MultiMatrix by itself", MultiMatrix(g_head)),
    CASE("MultiMatrix, two rows into itself", MultiMatrix(g_head - 8)),
    CASE("MultiMatrixReverse", MultiMatrixReverse(w.in)),
    CASE("MultiMatrixReverse by itself", MultiMatrixReverse(g_head)),
    CASE("LookAt", LookAt(w.in, w.in + 3, w.angles[0])),
    CASE("Scale", Scale(w.in[0], w.in[1], w.in[2])),
    CASE("ScaleCoord", ScaleCoord(w.in + 5)),
    CASE("ProportionalScale", ProportionalScale(w.in[0])),
    CASE("InverseMatrix", InverseMatrix()),
    CASE("push_placed", jet2_push_placed(w.in, w.in + 4, w.angles, w.angles + 3, w.angles + 6, w.in + 8, w.out)),
    CASE("push_placed, the translation alone", jet2_push_placed(w.in, 0, 0, 0, 0, 0, 0)),
    CASE("push_bone", jet2_push_bone(w.out, w.in, w.in + 3, w.angles, w.in + 6)),
    CASE("push_bone, the offset alone", jet2_push_bone(w.out, w.in, 0, 0, 0)),
    CASE("billboard_bone", jet2_billboard_bone(w.out, w.in)),
    CASE("node_visible", w.answer = jet2_node_visible(w.in, w.in + 3, fabsf(w.in[6]), 0)),
    CASE("node_visible, scaled", w.answer = jet2_node_visible(w.in, w.in + 3, fabsf(w.in[6]), 1)),
    CASE("transformed_visible", w.answer = jet2_transformed_visible(w.in, w.out)),
    CASE("translated_visible", w.answer = jet2_translated_visible(w.in, fabsf(w.in[6]), w.out)),
};

int main() {
    for (int i = 0; i < 4096; i++) {
        g_table[i].sin = sinf((float)i * 6.2831853f / 4096.0f);
        g_table[i].cos = cosf((float)i * 6.2831853f / 4096.0f);
    }
    const int kTrials = 4000;
    int failures = 0;
    for (const Case & c : kCases) {
        int different = 0, changed = 0;
        for (int trial = 0; trial < kTrials; trial++) {
            const World start = random_world();
            const World sse = run(start, c.sse);
            const World neon = run(start, c.neon);
            if (memcmp(&sse, &neon, sizeof sse) != 0) different++;
            if (memcmp(&sse, &start, sizeof sse) != 0) changed++;
        }
        // a case that writes nothing would pass whatever the code did (a sphere test answers 0 for most spheres)
        if (different != 0 || changed < kTrials / 50) {
            printf("FAIL %s: %d of %d trials differ, %d wrote something\n", c.name, different, kTrials, changed);
            failures++;
        }
    }
    printf("matrix lanes: %d functions and uses, %d failed\n", (int)(sizeof kCases / sizeof kCases[0]), failures);
    return failures != 0;
}
