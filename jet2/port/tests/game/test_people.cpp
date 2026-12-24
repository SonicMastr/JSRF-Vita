// The game's walks of a stage's people (CEffectList) from the table of jet2/port/game/people.h, and the matrices kept for
// their second pass (pose_keep.h), against the walks as the game writes them. The game's own text is compiled twice,
// without the edits (original.inc) and with them (patched.inc), both written by test_people.py into a folder outside
// the repository: the walks, the list's constructor and destructor, the element's Update, Draw, GetVisibility,
// DrawShadow_MAYBE and DrawSecondPass_MAYBE, and Progress::Animate. The state functions, TryStart, the poses of the
// animations and everything that draws are stubs that change the element as they like and write down what they are
// given.
//
// The table leaves an element alone that needs no drawing, so the element's distance, flags and visibility fall behind
// the table's. After every walk the test fills those with nonsense: an element's code that ran without them written back
// would read it and the logs would differ.
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>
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
static bool g_runsThisTick = true;    // TICK_EVERY
static unsigned g_poses;              // skeletons posed

static unsigned roll(unsigned sides) { return g_random() % sides; }
static float spread(float low, float high) { return low + (high - low) * (float)(g_random() % 100000) / 100000.0f; }
static uint64_t bits(float value) {
    uint32_t word;
    memcpy(&word, &value, 4);
    return word;
}
static void note(uint64_t value) { g_log.push_back(value); }
static void noteMatrix(const float * matrix) {
    for (int i = 0; i < 16; i++) note(bits(matrix[i]));
}

// --- the matrix stack: the same functions for both sides ---
static float g_stack[64][16];
static int g_top;

static float * GetCurrentMatrixPointer() { return g_stack[g_top]; }
static void PushMatrix() {
    memcpy(g_stack[g_top + 1], g_stack[g_top], 64);
    g_top++;
}
static void PopMatrix() { g_top--; }
static void StoreMatrix(float * out) { memcpy(out, g_stack[g_top], 64); }
static void SetTranslateTransformedCoord(float * v) {
    float * m = g_stack[g_top];
    for (int i = 0; i < 4; i++) m[12 + i] = (v[0] * m[i] + m[12 + i]) + (v[1] * m[4 + i] + v[2] * m[8 + i]);
}
static void TransformVertex(float * out, float * v) {
    const float * m = g_stack[g_top];
    const float x = v[0], y = v[1], z = v[2];
    for (int i = 0; i < 3; i++) out[i] = (x * m[i] + m[12 + i]) + (y * m[4 + i] + z * m[8 + i]);
}
static void RotateY(int angle) {
    if (angle == 0) return;
    const float c = (float)((angle >> 4) & 0x3FF) / 1024.0f, s = 1.0f - c;
    float * m = g_stack[g_top];
    for (int i = 0; i < 4; i++) {
        const float a = m[i], b = m[8 + i];
        m[i] = c * a - s * b;
        m[8 + i] = c * b + s * a;
    }
}
static float FAbs(float value) { return value < 0.0f ? -value : value; }
static float DrawScale() { return g_drawScale; }

#define TICK_EVERY(action) do { if (!g_runsThisTick) return; } while (0)

// --- the headers under test ---
// windows.h's, which the game's units have around it: no name in people.h may be one of these
#define near
#define far
#include "../../game/people.h"

#define PEOPLE_WORLD(space)                                                                                           \
    namespace space {                                                                                                 \
    typedef enum { eACTFLAG_NONE = 0 } eACTFLAG;                                                                      \
    typedef enum { eACTID_PLAYER_MIN = 1 } eACTID;                                                                    \
    struct CActBase {                                                                                                 \
        eACTFLAG m_ActFlag;                                                                                           \
        float m_fZ;                                                                                                   \
        CActBase(CActBase *, eACTID, eACTFLAG flags) : m_ActFlag(flags), m_fZ(0) {}                                   \
        virtual ~CActBase() {}                                                                                        \
    };                                                                                                                \
    struct ActMan { CActBase * GetAction(eACTID) { return nullptr; } };                                               \
    static ActMan g_actMan;                                                                                           \
    static ActMan * g_lpActMan = &g_actMan;                                                                           \
    struct ScratchPad {};                                                                                             \
    static ScratchPad g_scratchPad;                                                                                   \
    struct GLInterface {                                                                                              \
        void SetBlendFunc(int a, int b) { note(0x10000u + a * 4096 + b); }                                            \
        /* a view volume: inside 45 degrees of the z axis, in front of the camera */                                  \
        UINT SphereVisibility(D3DVECTOR4 * s) {                                                                       \
            return s->z + s->w > 0 && FAbs(s->x) < s->z + s->w && FAbs(s->y) < s->z + s->w;                           \
        }                                                                                                             \
    };                                                                                                                \
    static GLInterface g_gl;                                                                                          \
    static GLInterface * g_pMGameGLInterface = &g_gl;                                                                 \
    struct Motion;                                                                                                    \
    struct ProgressMesh { D3DVECTOR4 sphere; };                                                                       \
    struct ProgressMatrix { float m[16]; };                                                                           \
    struct Progress {                                                                                                 \
        int id;                                                                                                       \
        bool layered;   /* its Draw turns the matrix before it poses, as a class of the game's may */                 \
        void * entryList;                                                                                             \
        ProgressMesh * secondMesh, * meshes;                                                                          \
        UINT matrixCount;                                                                                             \
        ProgressMatrix * matrices;                                                                                    \
        float alphaOverride, stage1AlphaOffset;                                                                       \
        virtual void Draw(Motion * anim, float frame);                                                                \
        void Animate(Motion * anim, float frame);                                                                     \
        void DrawSecondBuffer() {                                                                                     \
            note(0x20000u + id);                                                                                      \
            for (UINT i = 0; i < matrixCount; i++) noteMatrix(matrices[i].m);                                         \
        }                                                                                                             \
    };                                                                                                                \
    void Progress::Draw(Motion * anim, float frame) {                                                                 \
        if (entryList != nullptr) {                                                                                   \
            PushMatrix();                                                                                             \
            if (layered) RotateY(0x1230);                                                                             \
            this->Animate(anim, frame);                                                                               \
            note(0x30000u + id);                                                                                      \
            note(bits(alphaOverride));                                                                                \
            note(bits(stage1AlphaOffset));                                                                            \
            for (UINT i = 0; i < matrixCount; i++) noteMatrix(matrices[i].m);                                         \
            PopMatrix();                                                                                              \
        }                                                                                                             \
    }                                                                                                                 \
    static void DrawAnimated(Progress * drawer, ProgressMesh *, Motion * anim, float time, int kind) {                \
        g_poses++;                                                                                                    \
        const short * words = reinterpret_cast<const short *>(anim);                                                  \
        for (UINT i = 0; i < drawer->matrixCount; i++) {                                                              \
            PushMatrix();                                                                                             \
            float offset[3] = {(float)(i + drawer->id % 3), time, (float)(words[0] + kind)};   /* the model's bones */  \
            SetTranslateTransformedCoord(offset);                                                                     \
            RotateY((int)(i * 640 + words[1]));                                                                       \
            StoreMatrix(drawer->matrices[i].m);                                                                       \
            PopMatrix();                                                                                              \
        }                                                                                                             \
    }                                                                                                                 \
    static float vDist(D3DVECTOR * a, D3DVECTOR * b) {                                                                \
        const float x = a->x - b->x, y = a->y - b->y, z = a->z - b->z;                                                \
        return __builtin_sqrtf(x * x + y * y + z * z);                                                                \
    }                                                                                                                 \
    struct PlayerAngles { int x, y, z; };                                                                             \
    struct PlayerSnapshot {                                                                                           \
        UINT count;                                                                                                   \
        D3DVECTOR positions[4];                                                                                       \
        int angle;                                                                                                    \
        Progress ** sharedObjects;                                                                                    \
    };                                                                                                                \
    static PlayerSnapshot g_snapshot;                                                                                 \
    static PlayerSnapshot * g_playerSnapshot = &g_snapshot;                                                           \
    struct EffectPathRecord { BYTE kind, variant, playOut_MAYBE, count; };                                            \
    static short g_motions[6][4];                                                                                     \
    static int g_nextElement;                                                                                         \
    struct CScatterEffect_MAYBE;                                                                                      \
    typedef void (CScatterEffect_MAYBE::*EffectState)();                                                              \
    struct CScatterEffect_MAYBE {                                                                                     \
        int id;                                                                                                       \
        D3DVECTOR position;                                                                                           \
        PlayerAngles angles;                                                                                          \
        UINT flags, state;                                                                                            \
        float distance, cameraDistance;                                                                               \
        int visibility, nearest, heading;                                                                             \
        float light, frame;                                                                                           \
        UINT kind;                                                                                                    \
        EffectPathRecord * record;                                                                                    \
        short * animation;                                                                                            \
        CScatterEffect_MAYBE * next;                                                                                  \
        explicit CScatterEffect_MAYBE(BYTE * from);                                                                   \
        virtual ~CScatterEffect_MAYBE() {}                                                                            \
        void given(int what);                                                                                         \
        void change(int what);                                                                                        \
        void State0() { change(0); }                                                                                  \
        void State1() { change(1); }                                                                                  \
        void State2() { change(2); }                                                                                  \
        void State3() { change(3); }                                                                                  \
        void State4() { change(4); }                                                                                  \
        void State5() { change(5); }                                                                                  \
        void State6() { change(6); }                                                                                  \
        void State7() { change(7); }                                                                                  \
        void State8() { change(8); }                                                                                  \
        virtual void Update();                                                                                        \
        virtual void TryStart() { change(9); }                                                                        \
        virtual void Draw();                                                                                          \
        virtual void DrawShadow_MAYBE();                                                                              \
        virtual void DrawSecondPass_MAYBE();                                                                          \
        int GetVisibility(Progress * object);                                                                         \
    };                                                                                                                \
    typedef CScatterEffect_MAYBE EffectElement;                                                                       \
    static EffectState g_effectStates[9] = {                                                                          \
        &CScatterEffect_MAYBE::State0, &CScatterEffect_MAYBE::State1, &CScatterEffect_MAYBE::State2,                  \
        &CScatterEffect_MAYBE::State3, &CScatterEffect_MAYBE::State4, &CScatterEffect_MAYBE::State5,                  \
        &CScatterEffect_MAYBE::State6, &CScatterEffect_MAYBE::State7, &CScatterEffect_MAYBE::State8};                 \
    static void place(CScatterEffect_MAYBE * element) {                                                               \
        element->position = {spread(-60, 60), spread(-20, 20), spread(-80, 120)};                                     \
        if (roll(5) == 0) element->position.z = spread(200, 900);                                                     \
        if (roll(4) == 0) element->position = {1.0f, 2.0f, 30.0f};   /* some stand in the same spot */                             \
    }                                                                                                                 \
    CScatterEffect_MAYBE::CScatterEffect_MAYBE(BYTE * from) {                                                         \
        record = reinterpret_cast<EffectPathRecord *>(from);                                                          \
        id = g_nextElement++;                                                                                         \
        place(this);                                                                                                  \
        angles = {0, 0, 0};                                                                                           \
        flags = 2;                                                                                                    \
        state = 0;                                                                                                    \
        distance = 0;                                                                                                 \
        cameraDistance = 0.0f;                                                                                        \
        visibility = -5;   /* the game's constructor leaves it unset */                                               \
        nearest = 0;                                                                                                  \
        heading = 0;                                                                                                  \
        light = (float)roll(3);                                                                                       \
        frame = 0.0f;                                                                                                 \
        kind = record->kind;                                                                                          \
        animation = g_motions[0];                                                                                     \
        next = nullptr;                                                                                               \
    }                                                                                                                 \
    void CScatterEffect_MAYBE::given(int what) {                                                                      \
        note(0x40000u + what);                                                                                        \
        note(id);                                                                                                     \
        note(flags);                                                                                                  \
        note(bits(cameraDistance));                                                                                   \
        note((uint32_t)visibility);                                                                                   \
        note(bits(position.x));                                                                                       \
    }                                                                                                                 \
    void CScatterEffect_MAYBE::change(int what) {                                                                     \
        given(what);                                                                                                  \
        switch (roll(14)) {                                                                                           \
        case 0: position.x += spread(-2, 2); position.z += spread(-2, 2); break;                                      \
        case 1: place(this); break;                                                                                   \
        case 2: flags ^= 2; break;                                                                                    \
        case 3: case 4: flags &= ~2u; break;                                                                          \
        case 5: state = roll(9); break;                                                                               \
        case 6: case 7: animation = g_motions[roll(3)]; frame = 0.5f * (float)roll(3); break;                         \
        case 8: angles.y = (int)roll(3) * 0x4000; break;                                                              \
        case 9: flags |= 1; break;                                                                                    \
        default: break;                                                                                               \
        }                                                                                                             \
    }                                                                                                                 \
    struct CScatterEffectPlain_MAYBE : CScatterEffect_MAYBE {                                                         \
        explicit CScatterEffectPlain_MAYBE(BYTE * from) : CScatterEffect_MAYBE(from) {}                               \
    };                                                                                                                \
    struct CScatterEffectFx_MAYBE : CScatterEffect_MAYBE {                                                            \
        explicit CScatterEffectFx_MAYBE(BYTE * from) : CScatterEffect_MAYBE(from) {}                                  \
        void DrawShadow_MAYBE() override {}                                                                           \
        void DrawSecondPass_MAYBE() override {}                                                                       \
    };                                                                                                                \
    struct CEffectList : CActBase {                                                                                   \
        EffectElement * first;                                                                                        \
        uintptr_t unused_0x48;   /* a DWORD of the game, where a pointer has 4 bytes */                               \
        CEffectList(CActBase * lpParent, eACTID ActID, eACTFLAG Flags, BYTE * table);                                 \
        virtual ~CEffectList();                                                                                       \
        void Exec0Default();                                                                                          \
        void Exec1Default();                                                                                          \
        void DrawListDefault(unsigned phase);                                                                         \
    };                                                                                                                \
    }

PEOPLE_WORLD(original)
PEOPLE_WORLD(patched)

namespace original {
#include "original.inc"
}
namespace patched {
#include "patched.inc"
}

// The list's table, or null: only the patched side has one.
static Jet2People<original::CScatterEffect_MAYBE> * table_of(original::CEffectList *) { return nullptr; }
static Jet2People<patched::CScatterEffect_MAYBE> * table_of(patched::CEffectList * list) {
    return reinterpret_cast<Jet2People<patched::CScatterEffect_MAYBE> *>(list->unused_0x48);
}

static unsigned g_behind;   // times the table was ahead of its element after a walk

// What the game reads of every element of the list: its own fields, or the table's where the table is ahead. Then the
// fields that are behind are filled with nonsense.
template <class List>
static void settle(List * list) {
    auto * const table = table_of(list);
    unsigned at = 0;
    for (auto * element = list->first; element != nullptr; element = element->next, at++) {
        const bool behind = table != nullptr && table->ahead[at] != 0;
        note(element->id);
        note(behind ? table->flags[at] : element->flags);
        note(bits(behind ? table->distance[at] : element->cameraDistance));
        note((uint32_t)(behind ? table->ahead[at] >> 1 : element->visibility));
        note(bits(element->position.x));
        note(bits(element->position.z));
        note(element->state);
        if (behind) {
            g_behind++;
            element->flags = 0xDEADBEEF;
            element->cameraDistance = -12345.0f;
            element->visibility = 77;
        }
    }
}

#define SCENE(space)                                                                                                  \
    static std::vector<uint64_t> scene_##space(unsigned seed, int frames, unsigned longest) {                         \
        using namespace space;                                                                                        \
        g_random.seed(seed);                                                                                          \
        g_log.clear();                                                                                                \
        g_nextElement = 0;                                                                                            \
        g_top = 0;                                                                                                    \
        for (int m = 0; m < 6; m++) {                                                                                 \
            g_motions[m][0] = (short)m;                                                                               \
            g_motions[m][1] = (short)(m * 977);                                                                       \
        }                                                                                                             \
        static Progress objects[0x31];                                                                                \
        static Progress * pointers[0x31];                                                                             \
        static ProgressMesh meshes[0x31];                                                                             \
        static ProgressMatrix matrices[0x31][8];                                                                      \
        static int some;                                                                                              \
        for (int kind = 0; kind < 0x31; kind++) {                                                                     \
            Progress & object = objects[kind];                                                                        \
            object.id = kind;                                                                                         \
            object.layered = roll(6) == 0;                                                                            \
            object.entryList = kind != 5 ? &some : nullptr;                                                           \
            meshes[kind].sphere = {spread(-1, 1), spread(0, 2), spread(-1, 1), spread(0.5f, 3)};                      \
            object.secondMesh = object.meshes = &meshes[kind];                                                        \
            object.matrixCount = 1 + roll(8);                                                                         \
            object.matrices = matrices[kind];                                                                         \
            memset(matrices[kind], 0, sizeof matrices[kind]);                                                         \
            pointers[kind] = &object;                                                                                 \
        }                                                                                                             \
        g_snapshot.sharedObjects = pointers;                                                                          \
        g_snapshot.count = 1 + roll(3);                                                                               \
        /* the lists, built by the game's constructor from a table of records, in memory that is not zero */           \
        alignas(16) static unsigned char memory[3][sizeof(CEffectList)];                                                          \
        static EffectPathRecord records[3][6001];                                                                     \
        CEffectList * lists[3];                                                                                       \
        /* often a few kinds only, so that people share a model, a spot, and more */                                  \
        const unsigned kindsUsed = 1 + roll(roll(2) ? 3 : 0x31);                                                      \
        auto build = [&](int at) {                                                                                    \
            const unsigned length = at == 0 && longest != 0 ? longest : roll(90);                                     \
            for (unsigned i = 0; i < length; i++) {                                                                   \
                records[at][i] = {(BYTE)(roll(9) == 0 ? 0x21 + roll(2) : roll(kindsUsed)), (BYTE)roll(0x30), 0, 0};   \
            }                                                                                                         \
            records[at][length] = {0xFF, 0, 0, 0};                                                                    \
            memset(memory[at], 0xAB, sizeof memory[at]);                                                              \
            lists[at] = new (memory[at]) CEffectList(nullptr, eACTID_PLAYER_MIN, eACTFLAG_NONE,                       \
                                                     reinterpret_cast<BYTE *>(records[at]));                          \
        };                                                                                                            \
        for (int at = 0; at < 3; at++) build(at);                                                                     \
        for (int frame = 0; frame < frames; frame++) {                                                                \
            g_drawScale = 1.0f + 0.5f * (float)roll(3);                                                               \
            for (UINT p = 0; p < g_snapshot.count; p++) {                                                             \
                g_snapshot.positions[p] = {spread(-40, 40), 0, spread(-40, 40)};                                      \
            }                                                                                                         \
            g_snapshot.angle = (int)roll(0x10000);                                                                    \
            const int ticks = 1 + (int)roll(2);                                                                       \
            for (int tick = 0; tick < ticks; tick++) {                                                                \
                g_frame = tick == 0 || roll(2) == 0;                                                                  \
                g_runsThisTick = roll(8) != 0;                                                                        \
                for (CEffectList * list : lists) {                                                                    \
                    list->Exec0Default();                                                                             \
                    settle(list);                                                                                     \
                    list->Exec1Default();                                                                             \
                    settle(list);                                                                                     \
                }                                                                                                     \
            }                                                                                                         \
            const int cameras = 1 + (roll(5) == 0);                                                                   \
            for (int camera = 0; camera < cameras; camera++) {                                                        \
                /* a camera: a turn about the y axis and a shift */                                                   \
                float * base = g_stack[g_top];                                                                        \
                memset(base, 0, 64);                                                                                  \
                base[0] = base[5] = base[10] = base[15] = 1.0f;                                                       \
                RotateY((int)roll(0x200));                                                                            \
                base[12] = spread(-10, 10);                                                                           \
                base[13] = spread(-4, 4);                                                                             \
                base[14] = spread(-5, 20);                                                                            \
                for (CEffectList * list : lists) {                                                                    \
                    list->DrawListDefault(roll(9) == 0 ? 7 : 0);                                                      \
                    note(bits(list->m_fZ));                                                                           \
                    settle(list);                                                                                     \
                }                                                                                                     \
                note((uint32_t)g_top);                                                                                \
            }                                                                                                         \
            /* a stage change between two walks: a list goes and another is made at its address */                    \
            if (roll(10) == 0) {                                                                                      \
                const int at = (int)roll(3);                                                                          \
                lists[at]->~CEffectList();                                                                            \
                build(at);                                                                                            \
            }                                                                                                         \
        }                                                                                                             \
        for (CEffectList * list : lists) list->~CEffectList();                                                        \
        return g_log;                                                                                                 \
    }

SCENE(original)
SCENE(patched)

int main() {
    int failures = 0;
    unsigned long compared = 0, posedOriginal = 0, posedPatched = 0;
    for (unsigned seed = 1; seed <= 301; seed++) {
        // the last one has a list longer than a table takes: it is walked as the game does
        const unsigned longest = seed == 301 ? Jet2People<patched::CScatterEffect_MAYBE>::kMost + 100 : 0;
        const int frames = seed == 301 ? 4 : 12;
        g_poses = 0;
        const std::vector<uint64_t> expected = scene_original(seed, frames, longest);
        posedOriginal += g_poses;
        g_poses = 0;
        const std::vector<uint64_t> got = scene_patched(seed, frames, longest);
        posedPatched += g_poses;
        compared += expected.size();
        if (expected != got) {
            size_t at = 0;
            while (at < expected.size() && at < got.size() && expected[at] == got[at]) at++;
            printf("people differ for seed %u at word %zu of %zu (%zu)\n", seed, at, expected.size(), got.size());
            if (++failures > 5) break;
        }
    }
    if (g_behind == 0) {
        printf("the table never left an element alone\n");
        failures++;
    }
    if (jet2_pose_keep.given == 0 || posedPatched >= posedOriginal) {
        printf("no second pass took the kept matrices (%lu poses against %lu)\n", posedPatched, posedOriginal);
        failures++;
    }
    printf("people: %lu words compared, %lu poses against %lu, %u kept poses given, %d differences\n", compared,
           posedPatched, posedOriginal, jet2_pose_keep.given, failures);
    return failures != 0;
}
