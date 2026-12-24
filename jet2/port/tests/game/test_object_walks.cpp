// The pickups' walks with jet2/port/game/object_patches.py's edits (asks ahead, and a pickup that GetFadeInView would
// refuse needs no matrix) against the walks as the game writes them. The game's own text is compiled twice, without the
// edits (original.inc) and with them (patched.inc), written by test_object_walks.py into a folder outside the repository:
// PickupList's two Exec walks and its draw, and CActBase::GetFadeInView. Everything they call is a stub that writes
// down what it is given. Both sides run on equal lists with equal random changes, over many ticks and frames; the
// switch is on for some runs, off for others and turns during some.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <random>
#include <vector>

typedef uint8_t BYTE;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef int BOOL;
#define FALSE 0
#define TRUE 1

struct D3DVECTOR {
    float x, y, z;
};
struct D3DVECTOR4 {
    float x, y, z, w;
};

static std::vector<uint64_t> g_log;   // what the game's text did and was given, in order
static std::mt19937 g_random;
static float g_drawScale = 1.0f;
static BOOL g_frame = 1;
static float g_step = 1.0f;
static bool g_runsThisTick = true;    // TICK_EVERY
static bool g_late;                   // jet2_flags_kept
static bool g_switch;                 // JET2_M33_PICKUPS
static unsigned long g_asks, g_matrices;

static unsigned roll(unsigned sides) { return g_random() % sides; }
static float spread(float low, float high) { return low + (high - low) * (float)(g_random() % 100000) / 100000.0f; }
static uint64_t bits(float value) {
    uint32_t word;
    memcpy(&word, &value, 4);
    return word;
}
static void note(uint64_t value) { g_log.push_back(value); }

// --- the matrix stack, as engine/MatrixStack.cpp sums: row 3 and TransformVertex are the same transform_point ---
static float g_stack[64][16];
static int g_top;
static void PushMatrix() {
    g_matrices++;
    memcpy(g_stack[g_top + 1], g_stack[g_top], 64);
    g_top++;
}
static void PopMatrix() { g_top--; }
static void point_through(float * out, const float * m, float x, float y, float z, int lanes) {
    for (int i = 0; i < lanes; i++) out[i] = (x * m[i] + m[12 + i]) + (y * m[4 + i] + z * m[8 + i]);
}
static void SetTranslateTransformedCoord(float * v) {
    float * m = g_stack[g_top];
    point_through(m + 12, m, v[0], v[1], v[2], 4);
}
static void TransformVertex(float * out, float * v) {
    const float * m = g_stack[g_top];
    if (v == 0) {
        memcpy(out, m + 12, 12);
        return;
    }
    point_through(out, m, v[0], v[1], v[2], 3);
}
static void Scale(float x, float y, float z) {
    float * m = g_stack[g_top];
    for (int i = 0; i < 4; i++) {
        m[i] *= x;
        m[4 + i] *= y;
        m[8 + i] *= z;
    }
}
static void noteMatrix() {
    for (int i = 0; i < 16; i++) note(bits(g_stack[g_top][i]));
}
static float DrawScale() { return g_drawScale; }

#define TICK_EVERY(action) do { if (!g_runsThisTick) return; } while (0)
static int jet2_flags_kept() { return g_late; }

#define JET2_ASK(address) (g_asks++, __builtin_prefetch(address))
extern "C" int jet2_m33_pickups_on(void) { return g_switch; }
extern "C" int jet2_m33_particles_on(void) { return g_switch; }
extern "C" int jet2_m33_objects_on(void) { return g_switch; }
// windows.h's, which the game's units have around them: no name in the headers may be one of these
#define near
#define far
#include "../../game/object_walks.h"

#define PICKUP_WORLD(space)                                                                                           \
    namespace space {                                                                                                 \
    typedef int eGLOBAL;                                                                                              \
    struct GLInterface {                                                                                              \
        void SetNormalizeNormals(BOOL on) { note(0x100 + on); }                                                       \
        void SetAlphaTestEnable(BOOL on) { note(0x200 + on); }                                                        \
        /* a view volume: inside 45 degrees of the z axis, in front of the camera */                                  \
        UINT SphereVisibility(D3DVECTOR4 * s) {                                                                       \
            return s->z + s->w > 0 && fabsf(s->x) < s->z + s->w && fabsf(s->y) < s->z + s->w;                         \
        }                                                                                                             \
    };                                                                                                                \
    static GLInterface g_gl;                                                                                          \
    static GLInterface * g_pMGameGLInterface = &g_gl;                                                                 \
    static float DrawScale() { return ::g_drawScale; }                                                                \
    struct Motion { short head, frames; };                                                                            \
    struct Progress {                                                                                                 \
        int id;                                                                                                       \
        float alphaOverride, stage1AlphaOffset;                                                                       \
        virtual void Draw(Motion * motion, float frame) {                                                             \
            note(0x300 + id);                                                                                         \
            note(motion->frames);                                                                                     \
            note(bits(frame));                                                                                        \
            note(bits(alphaOverride));                                                                                \
            note(bits(stage1AlphaOffset));                                                                            \
            noteMatrix();                                                                                             \
        }                                                                                                             \
    };                                                                                                                \
    static Progress g_models[18];                                                                                     \
    static Progress * g_miscFile1Pointers[18];                                                                        \
    static Motion g_motionRecords[9];                                                                                 \
    static Motion * g_miscFile4Pointers[9];                                                                           \
    struct Results {};                                                                                                \
    struct ColliderSphereQuery { int mask; void * a, * b; Results * results; };                                       \
    struct Pickup {                                                                                                   \
        D3DVECTOR position;                                                                                           \
        DWORD type;                                                                                                   \
        int regionHandle;                                                                                             \
        DWORD hideFrames;                                                                                             \
        BOOL visible;                                                                                                 \
        BOOL drawn;                                                                                                   \
        float model0Frame, model1Frame, scale, light;                                                                 \
        ColliderSphereQuery query;                                                                                    \
    };                                                                                                                \
    struct StageRegions { bool marked[8]; int IsRegionMarked(int region) { return region >= 0 && marked[region]; } }; \
    static StageRegions g_stageRegions;                                                                               \
    struct Collisions { void addColliderSphereQuery(ColliderSphereQuery * q) { note(0x400 + q->mask); } };            \
    static Collisions g_collisionManager;                                                                             \
    struct ActMan { int GetGlobal(eGLOBAL) { return (int)::roll(3); } };                                              \
    static ActMan g_actMan;                                                                                           \
    static ActMan * g_lpActMan = &g_actMan;                                                                           \
    static void addModOrClamp(Motion * motion, float * time, float add, BOOL) {                                       \
        *time += add;                                                                                                 \
        while (*time >= (float)motion->frames) *time -= (float)motion->frames;                                         \
    }                                                                                                                 \
    struct CActBase {                                                                                                 \
        int GetFadeInView(float * out);                                                                               \
    };                                                                                                                \
    struct PickupList : CActBase {                                                                                    \
        Pickup * allocatedPickups;                                                                                    \
        UINT count;                                                                                                   \
        void Exec0Default();                                                                                          \
        void Exec1Default();                                                                                          \
        void DrawListDefault(unsigned phase);                                                                         \
    };                                                                                                                \
    static void NetItemTaken(PickupList *, UINT item) { note(0x500 + item); }                                         \
    }

PICKUP_WORLD(original)
PICKUP_WORLD(patched)

namespace original {
#include "original.inc"
}
namespace patched {
// the test's D3DVECTOR4 and matrix functions; DrawScale and the interface are the space's own
#include "../../game/pickup_view.h"
#include "patched.inc"
}

#define PICKUP_RUN(space)                                                                                             \
    static std::vector<uint64_t> run_##space(unsigned seed, int mode, int ticks) {                                    \
        using namespace space;                                                                                        \
        g_random.seed(seed);                                                                                          \
        g_log.clear();                                                                                                \
        g_drawScale = 1.0f;                                                                                           \
        for (int i = 0; i < 18; i++) {                                                                                \
            g_models[i] = Progress();                                                                                 \
            g_models[i].id = i;                                                                                       \
            g_miscFile1Pointers[i] = &g_models[i];                                                                    \
        }                                                                                                             \
        for (int i = 0; i < 9; i++) {                                                                                 \
            g_motionRecords[i].frames = (short)(3 + roll(40));                                                        \
            g_miscFile4Pointers[i] = &g_motionRecords[i];                                                             \
        }                                                                                                             \
        const UINT count = roll(5) == 0 ? roll(9) : 1 + roll(200);                                                    \
        std::vector<Pickup> pickups(count);   /* exactly as long as the list, so that ASan sees a step past it */     \
        for (UINT i = 0; i < count; i++) {                                                                            \
            Pickup & p = pickups[i];                                                                                  \
            memset(&p, 0, sizeof p);                                                                                  \
            p.position = D3DVECTOR{ spread(-700, 700), spread(-100, 100), spread(-700, 700) };                        \
            p.type = roll(20) == 0 ? 6 : roll(6);                                                                     \
            p.regionHandle = (int)roll(9) - 1;                                                                        \
            p.visible = roll(5) != 0;                                                                                 \
            p.scale = 1.0f;                                                                                           \
            p.light = spread(0, 1);                                                                                   \
            p.query.mask = (int)i;                                                                                    \
        }                                                                                                             \
        PickupList list;                                                                                              \
        list.allocatedPickups = pickups.data();                                                                       \
        list.count = count;                                                                                           \
        static Results results;                                                                                       \
        for (int tick = 0; tick < ticks; tick++) {                                                                    \
            g_frame = roll(3) != 0;                                                                                   \
            g_late = roll(8) == 0;                                                                                    \
            g_runsThisTick = roll(10) != 0;                                                                           \
            g_step = g_frame && roll(2) ? 1.0f : 0.5f;                                                                \
            g_switch = mode == 1 || (mode == 2 && (tick / 3) % 2 == 0);                                               \
            if (roll(20) == 0) g_drawScale = spread(0.5f, 2.0f);                                                      \
            for (int i = 0; i < 8; i++) g_stageRegions.marked[i] = roll(4) != 0;                                      \
            if (count != 0 && roll(3) == 0) pickups[roll(count)].query.results = &results;                            \
            list.Exec0Default();                                                                                      \
            list.Exec1Default();                                                                                      \
            /* a camera: a turn about y and a place */                                                                \
            g_top = 0;                                                                                                \
            const float c = spread(-1, 1), s = (roll(2) ? 1.0f : -1.0f) * sqrtf(1.0f - c * c);                       \
            const float camera[16] = { c, 0, s, 0, 0, 1, 0, 0, -s, 0, c, 0,                                           \
                                       spread(-300, 300), spread(-50, 50), spread(-300, 500), 1 };                    \
            memcpy(g_stack[0], camera, sizeof camera);                                                                \
            list.DrawListDefault(0);                                                                                  \
            list.DrawListDefault(1);                                                                                  \
            list.DrawListDefault(2);                                                                                  \
            note(g_top);                                                                                              \
            for (const Pickup & p : pickups) {                                                                        \
                note(p.visible); note(p.drawn); note(p.hideFrames); note(bits(p.model0Frame));                        \
                note(bits(p.model1Frame)); note(bits(p.scale)); note(p.query.results != nullptr);                     \
                if (p.query.results && roll(4) == 0) const_cast<Pickup &>(p).query.results = nullptr;                 \
            }                                                                                                         \
            for (int i = 0; i < 18; i++) { note(bits(g_models[i].alphaOverride)); note(bits(g_models[i].stage1AlphaOffset)); } \
        }                                                                                                             \
        return g_log;                                                                                                 \
    }

PICKUP_RUN(original)
PICKUP_RUN(patched)

// The asks of the other walks read the slot array and the order only within their lengths (ASan), and ask for nothing
// past the end or for a free slot.
static int test_asks() {
    std::vector<int *> slots(7, nullptr);
    std::vector<int> order(7);
    static int element[64];
    for (int i = 0; i < 7; i++) {
        order[i] = 6 - i;
        if (i % 2 == 0) slots[i] = element;
    }
    const unsigned long before = g_asks;
    for (int at = 0; at < 20; at++) {
        jet2_ask_slot<0>(slots.data(), at, 7);
        jet2_ask_sorted<0>(slots.data(), order.data(), at, 7);
        jet2_ask_element<0>(element, at, 5u);
    }
    return g_asks - before == 4 + 4 + 5 ? 0 : 1;
}

int main() {
    int failures = test_asks();
    if (failures != 0) printf("the asks' bounds are wrong\n");
    unsigned long compared = 0, without = 0, with = 0;
    for (unsigned seed = 1; seed <= 600; seed++) {
        const int mode = (int)(seed % 3);   // the switch off, on, turning
        g_matrices = 0;
        const std::vector<uint64_t> expected = run_original(seed, mode, 30);
        const unsigned long pushes = g_matrices;
        g_matrices = 0;
        const unsigned long asked = g_asks;
        const std::vector<uint64_t> got = run_patched(seed, mode, 30);
        compared += expected.size();
        if (mode == 1) {
            without += pushes;
            with += g_matrices;
        }
        if (expected != got) {
            printf("the pickups differ for seed %u (%zu words against %zu)\n", seed, got.size(), expected.size());
            failures++;
        }
        if (mode == 0 && (g_asks != asked || g_matrices != pushes)) {
            printf("switched off, the walks still differ (seed %u)\n", seed);
            failures++;
        }
    }
    if (!g_asks || with >= without) {
        printf("switched on, nothing was asked for or no matrix was left out (%lu of %lu)\n", with, without);
        failures++;
    }
    printf("object walks: %lu words compared, %lu of %lu pushes made, %d differences\n", compared, with, without,
           failures);
    return failures != 0;
}
