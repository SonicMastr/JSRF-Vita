// The stage's sorted list made by a job (game/stage_list.h, M35) against the game's own code, over random stages,
// matrices and regions. The game's functions are compiled from its text twice, without the edits of
// game/stage_list_patches.py (original_*.inc) and with them (patched_*.inc), written by test_stage_list.py into a folder
// outside the repository. The job runs on a thread of its own through the port's hand-over (game/stage_list_worker.h),
// or in place as without a fourth core. The matrix stack is engine/MatrixStack.cpp's: its sums are
// engine/matrix_ops.h's, which the assembly test (asm_diff/MatrixStack_test.cpp) holds to the game's assembly.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <random>
#include <thread>
#include <vector>

#include "../engine/matrix_ops.h"
#include "../engine/view_volume.h"
#include "../gxm/wake.h"
#include "stage_list_glue.h"
#include "stage_list_known.h"
#include "stage_list_worker.h"
#include "walk_ahead.h"

typedef uint8_t BYTE;
typedef uint16_t WORD;
typedef uint32_t DWORD;
typedef unsigned int UINT;
typedef int BOOL;
#define FALSE 0
#define TRUE 1
#define fmin jet2_fmin   // the game's own fmin (engine/MMath.cpp), not C99's
// windows.h's, which the game's units have around them: no name in the headers may be one of these
#define near
#define far

struct D3DVECTOR {
    float x, y, z;
};
struct D3DVECTOR4 {
    float x, y, z, w;
};

// --- the matrix stack (engine/MatrixStack.cpp) and the game's float helpers ---
static float g_matrixStack[64][16];
static float * g_top = g_matrixStack[0];
static unsigned long long g_pushes;   // PushMatrix calls: none when the job's list is taken
static float * GetCurrentMatrixPointer() { return g_top; }
static void PushMatrix() {
    g_pushes++;
    engine::matrix::copy_matrix(g_top + 16, g_top);
    g_top += 16;
}
static void PopMatrix() { g_top -= 16; }
static void LoadMatrix(float * m) { engine::matrix::copy_matrix(g_top, m); }
static void MultiMatrix(float * m) { engine::matrix::multiply(g_top, m, g_top); }
static void SetTranslateTransformedCoord(float * v) { engine::matrix::translate_transformed_row(g_top, g_top, v); }
static void TransformVertex(float * out, float * v) { engine::matrix::transform_vertex(out, g_top, v); }
static void TransformNormal(float * out, float * v) { engine::matrix::transform_normal(out, g_top, v); }
static float vNorm(D3DVECTOR * v) { return sqrtf(v->x * v->x + v->y * v->y + v->z * v->z); }
static float fmin(float x, float y) { return y >= x ? x : y; }

// --- the view volume (MUSASHI/DeviceLights.cpp) ---
float g_viewVolume[4][2];
float g_someMin, g_someMax;
static std::vector<uint64_t> g_draw;     // what was drawn, with the state it was drawn with
static std::vector<int> g_answers;       // what each sphere test answered, in order
// The state the game's setters leave on the device, which every draw sees.
struct Device {
    int lighting, specular, texture[2], textureOps[2], addressMode[2], texCoordIndex[2], fog, alphaBlend;
};
static Device g_device;
struct GLInterface {
    UINT SphereVisibility(D3DVECTOR4 * sphere) {
        const UINT answer = engine::sphere_visibility(*sphere, g_viewVolume, g_someMin, g_someMax);
        g_answers.push_back(answer != 0);
        return answer;
    }
    void setLighting(BOOL on) { g_device.lighting = on; }
    void setFogEnable(BOOL on) { g_device.fog = on; }
    void setAlphaBlendEnabled(BOOL on) { g_device.alphaBlend = on; }
    void setSpecularEnable(BOOL on) { g_device.specular = on; }
    void setTextureByIndex(int stage, int index) { g_device.texture[stage] = index; }
    void setTextureOps(int stage, int setting) { g_device.textureOps[stage] = setting; }
    void SetAddressMode(int stage, int value) { g_device.addressMode[stage] = value; }
    void setTexCoordIndex(int stage, int value) { g_device.texCoordIndex[stage] = value; }
};
static GLInterface g_gl;
static GLInterface * g_pMGameGLInterface = &g_gl;

static void note(uint64_t value) { g_draw.push_back(value); }
static void note_matrix(const float * m) {
    for (int i = 0; i < 16; i++) {
        uint32_t word;
        memcpy(&word, &m[i], 4);
        note(word);
    }
}
static void note_device() {
    const int * word = (const int *)&g_device;
    for (size_t i = 0; i < sizeof g_device / sizeof(int); i++) note((uint32_t)word[i]);
}

// --- the game's records (JSRF/Mission/RacePathManager.hpp, JSRF/Effect/CLensFlare.hpp) ---
struct ProgressMeshPart {
    DWORD triangles, firstIndex, partTextureIndex;
    int texture;
    void * partSphere;
};
struct ProgressMatrix {
    float m[16];
};
struct ProgressMesh {
    void * entry;
    ProgressMeshPart * parts;
    UINT partCount;
    ProgressMatrix nodeMatrix;
    D3DVECTOR4 sphere;
    void * colouredEntry;   // Progress::DrawFlat's, of a model with flags 0x10
};
struct Progress;
struct Motion;
struct EntryList {
    void DrawEntryRange(void * entry, DWORD triangles, DWORD firstIndex) {
        note(0x400);
        note((uintptr_t)entry);
        note(triangles);
        note(firstIndex);
        note_matrix(g_top);
        note_device();
    }
};
struct Progress {
    DWORD flags;
    UINT drawMode;
    EntryList * entryList;
    ProgressMesh * meshes;
    UINT matrixCount;
    float stage1AlphaOffset;
    UINT stage1Key;
    ProgressMatrix * matrices;
    ProgressMesh * secondMesh;
    int GetPartTexture(UINT index) { return (int)index * 3; }
    void Draw(Motion * anim, float frame);
    void DrawMeshes(ProgressMesh * mesh, int function);
    void DrawMode2(Motion * anim, float frame);
    void DrawMode6(Motion * anim, float frame);
    void DrawFlat(ProgressMesh * meshes, ProgressMesh * secondMesh_MAYBE);
};
struct StageObject {
    float matrix[16];
    int model;
    int type;
    DWORD unused_0x48;
    float modelValue_MAYBE;
};
struct StagePointer {
    void * p;
};
struct StageObjectGroup {
    StagePointer objects;
    UINT count;
};
struct StageVisuals {
    StagePointer groups;
    StagePointer regions;
    UINT count;
};
struct StageModel {
    DWORD kind;
    void * textures;
    BOOL lighting;
    Progress * progress;
    int refs;
};
struct StageDraw {
    StageObject * object;
    float depth;
    DWORD key;
    StageDraw * next;
};
struct StageBin {
    StageVisuals * fileVisuals;
    StageModel * models;
    StageDraw * draws;
    UINT drawCount;
    StageDraw * drawList;
    StageDraw ** drawTail;
    StageDraw * buckets[256];
    StageDraw ** bucketTails[256];
    void RadixPass(UINT shift);
    float ListSorted();
    float ListSortedOriginal();
    void DrawSorted();
    void DrawSortedOriginal();
    void DrawStatic();
    void DrawStaticOriginal();
    void DrawTransparent();
    void DrawTransparentOriginal();
    Progress * progresses[1][5];   // the backdrops'
    void * textureAnims[1][5];
    float animFrames[1][5];
    UINT animGroup;
};
struct CStageRegions {
    DWORD visible[8];
};
static CStageRegions g_stageRegions;
static BOOL IsRegionVisible(CStageRegions * regions, int id) {
    return id >= 0 && (regions->visible[id >> 5] & (1 << (id & 0x1F)));
}

// --- the log's globals the draw's text uses ---
static BOOL g_lighting;
static DWORD g_specularEnable;
static int g_texIndexPerStage[4];
static DWORD g_textureOps[4];
static UINT g_objectCount;
static BOOL g_fogEnable, g_alphaBlendEnabled;
struct CTextureSlots {
    int getTexIndex(UINT key) { return key == 0xFFFFFFFF ? -1 : (int)(key % 5) - 1; }
};
static CTextureSlots g_textureSlots;
static void StoreMatrix(float * out) { engine::matrix::copy_matrix(out, g_top); }
static void (Progress::* g_progressDrawFuncs[7])(Motion * anim, float frame) = {
    NULL, NULL, &Progress::DrawMode2, &Progress::DrawMode2, NULL, NULL, &Progress::DrawMode6};
static void (* g_meshDrawFuncs[7])(Progress * progress, ProgressMesh * mesh);
static void DrawAnimated(Progress *, ProgressMesh *, Motion *, float, int) { abort(); }   // DrawSorted's motion is 0

// --- the game's text ---
extern "C" int jet2_list_asks(void) { return 1; }   // game/stage_patches.py's asks
// How long a static draw waits for the job (stage_list.h's 100 us). The test sets it so that the PC's scheduling
// decides nothing: long, so that no draw goes on without the job, or zero with a job that is held back.
static unsigned g_patienceUs = 10000000;
#define JET2_LIST_STATIC_PATIENCE_US g_patienceUs
#include "stage_list.h"

// --- the port's side (game/stage_list_glue.cpp), with a std::thread for the worker ---
extern "C" {
Jet2KnownMeshes jet2_known_meshes;
}
static bool g_threaded = true;
static int g_counting = 1;
static int g_takes, g_checking, g_draws, g_answersOn, g_skips, g_statics;
static jet2::gxm::CvWakeSignal g_work, g_finished;
static jet2::stage_list::HandOver g_handOver(g_work, g_finished);
static unsigned long long g_reportedLines;

static bool g_hold;                      // the job posted next waits on the worker until it is let go
static std::atomic<bool> g_letGo{false};
static void (*g_heldRun)(void *);
static void held_job(void * argument) {
    while (!g_letGo.load(std::memory_order_acquire)) std::this_thread::yield();
    g_heldRun(argument);
}
extern "C" void jet2_list_post(void (*run)(void *), void * argument) {
    if (!g_threaded) {
        run(argument);
        return;
    }
    if (g_hold) {
        g_heldRun = run;
        g_letGo.store(false, std::memory_order_relaxed);
        run = held_job;
    }
    g_handOver.post(run, argument, 0);
}
extern "C" void jet2_list_publish(unsigned * cell, unsigned value) { __atomic_store_n(cell, value, __ATOMIC_RELEASE); }
extern "C" unsigned jet2_list_published(const unsigned * cell) { return __atomic_load_n(cell, __ATOMIC_ACQUIRE); }
extern "C" void jet2_list_wait(void) {
    if (g_threaded) g_handOver.wait([] { return jet2_list_now_us(); });
}
extern "C" unsigned long long jet2_list_now_us(void) {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
extern "C" int jet2_list_counting(void) { return g_counting; }
extern "C" int jet2_list_checking(void) { return g_checking; }
extern "C" int jet2_list_takes(void) { return g_takes; }
extern "C" int jet2_list_draws(void) { return g_draws; }
extern "C" int jet2_list_answers(void) { return g_answersOn; }
extern "C" int jet2_list_skips(void) { return g_skips; }
extern "C" int jet2_list_statics_on(void) { return g_statics; }
extern "C" void jet2_list_report(const Jet2ListNumbers *) { g_reportedLines++; }

#include "original_radix.inc"
#define ListSorted ListSortedOriginal
#include "original_list.inc"
#undef ListSorted
#include "patched_list.inc"
#include "original_mesh.inc"
#define IsMeshVisible IsMeshVisiblePatched
#define DrawMesh4 DrawMesh4Patched
#include "patched_mesh.inc"
#undef IsMeshVisible
#undef DrawMesh4
// the backdrops' host mark and the doors after the static objects, which see the state the objects left
static void note_device();
static void HostBackdrop(int on) { g_draw.push_back(0x700 + on); }
static void NetDoorsHalls(StageBin *) {
    g_draw.push_back(0x800);
    g_draw.push_back(g_lighting);
    note_device();
}
#define DrawSorted DrawSortedOriginal
#define DrawStatic DrawStaticOriginal
#define DrawTransparent DrawTransparentOriginal
#include "original_draw.inc"
#undef DrawSorted
#undef DrawStatic
#undef DrawTransparent
#include "stage_list_skip.h"
#include "patched_draw.inc"
#include "patched_progress.inc"

static int g_failures;
#define CHECK(condition)                                               \
    do {                                                               \
        if (!(condition)) {                                            \
            if (g_failures++ < 20) printf("FAIL line %d: %s\n", __LINE__, #condition); \
        }                                                              \
    } while (0)

// The mesh functions, with or without the edits. drawMode 2's (DrawMesh3 and 6) draw their parts when IsMeshVisible says
// so; drawMode 6's is DrawMesh4's text. Progress::Draw, DrawMeshes, DrawMode2 and DrawMode6 are the game's text.
static bool g_patchedMeshes;
static uint32_t bits_of(float value) {
    uint32_t bits;
    memcpy(&bits, &value, 4);
    return bits;
}
static void mesh_function_3(Progress * progress, ProgressMesh * mesh) {
    if (!(g_patchedMeshes ? IsMeshVisiblePatched(progress->flags, mesh) : IsMeshVisible(progress->flags, mesh))) return;
    for (UINT i = 0; i < mesh->partCount; i++) {
        note(bits_of(progress->stage1AlphaOffset));   // DrawMesh3's case 4 reads it
        progress->entryList->DrawEntryRange(mesh->entry, mesh->parts[i].triangles, mesh->parts[i].firstIndex);
        g_objectCount++;
    }
}
static void mesh_function_4(Progress * progress, ProgressMesh * mesh) {
    if (g_patchedMeshes) DrawMesh4Patched(progress, mesh);
    else DrawMesh4(progress, mesh);
}
void Progress::DrawFlat(ProgressMesh * flat, ProgressMesh *) {
    PushMatrix();
    if (g_lighting != FALSE) {
        g_lighting = FALSE;
        g_pMGameGLInterface->setLighting(FALSE);
    }
    if (g_texIndexPerStage[0] != -1) {
        g_texIndexPerStage[0] = -1;
        g_pMGameGLInterface->setTextureByIndex(0, -1);
    }
    for (UINT i = 0; i < matrixCount; i++, flat++) {
        if (flat->colouredEntry != 0) {
            LoadMatrix(matrices[i].m);
            entryList->DrawEntryRange(flat->colouredEntry, 1, 0);
            g_objectCount++;
        }
    }
    PopMatrix();
}

// The state a DrawSorted starts from: random, the device's as the game's shadows say (which the game keeps them as), but
// for stage 1's texture, sometimes bound while the shadow says none.
struct Start {
    BOOL lighting;
    DWORD specular;
    int texture0, texture1, bound1;
    BOOL fog, alphaBlend;
    DWORD ops1;
    int address1, coordinate1;
    std::vector<float> alphaOffsets;
};

enum Draw { kSorted, kStatic, kTransparent };

// One of the stage's draws from that state: every part drawn with its matrix and state, and what is left behind.
static std::vector<uint64_t> drawn(StageBin & bin, Draw draw, bool patched, const Start & start,
                                   std::vector<Progress> & progresses) {
    g_fogEnable = start.fog;
    g_alphaBlendEnabled = start.alphaBlend;
    g_lighting = start.lighting;
    g_specularEnable = start.specular;
    g_texIndexPerStage[0] = start.texture0;
    g_texIndexPerStage[1] = start.texture1;
    g_textureOps[1] = start.ops1;
    g_device = Device{start.lighting, (int)start.specular, {start.texture0, start.bound1}, {2, (int)start.ops1},
                      {1, start.address1}, {0, start.coordinate1},
                      start.fog, start.alphaBlend};
    for (size_t i = 0; i < progresses.size(); i++) progresses[i].stage1AlphaOffset = start.alphaOffsets[i];
    g_objectCount = 0;
    g_draw.clear();
    g_answers.clear();
    g_patchedMeshes = patched;
    float * const top = g_top;
    if (draw == kSorted) patched ? bin.DrawSorted() : bin.DrawSortedOriginal();
    else if (draw == kStatic) patched ? bin.DrawStatic() : bin.DrawStaticOriginal();
    else patched ? bin.DrawTransparent() : bin.DrawTransparentOriginal();
    CHECK(g_top == top);
    note(g_objectCount);
    note(g_lighting);
    note(g_specularEnable);
    note(g_texIndexPerStage[0]);
    note(g_texIndexPerStage[1]);
    note(g_textureOps[1]);
    note(g_fogEnable);
    note(g_alphaBlendEnabled);
    note_device();
    for (const Progress & progress : progresses) note(bits_of(progress.stage1AlphaOffset));
    return g_draw;
}

// --- random stages ---
static std::mt19937 g_random(35);
static int pick(int from, int to) { return std::uniform_int_distribution<int>(from, to)(g_random); }
static float real(float from, float to) { return std::uniform_real_distribution<float>(from, to)(g_random); }
static bool one_in(int n) { return pick(1, n) == 1; }

static Start random_start(const std::vector<Progress> & progresses) {
    Start start = {one_in(2), (DWORD)one_in(2), pick(-1, 9), pick(-1, 9), 0, (BOOL)one_in(2), (BOOL)one_in(2),
                   (DWORD)pick(0, 4), pick(1, 3), pick(0, 1), {}};
    start.bound1 = start.texture1 == -1 && one_in(4) ? pick(0, 9) : start.texture1;
    for (size_t k = 0; k < progresses.size(); k++) start.alphaOffsets.push_back(real(-1.0f, 1.0f));
    return start;
}

static void random_matrix(float * m, float scale, float shift) {
    for (int row = 0; row < 3; row++) {
        for (int c = 0; c < 3; c++) m[row * 4 + c] = (row == c ? 1.0f : 0.0f) + real(-scale, scale);
        m[row * 4 + 3] = 0.0f;
    }
    for (int c = 0; c < 3; c++) m[12 + c] = real(-shift, shift);
    m[15] = 1.0f;
}

static void random_sphere(D3DVECTOR4 & s, float around) {
    s.x = real(-around, around);
    s.y = real(-around, around);
    s.z = real(-around, around);
    s.w = one_in(8) ? 0.0f : real(0.0f, 8.0f);
}

struct World {
    std::vector<std::vector<StageObject>> objects;
    std::vector<StageObjectGroup> groups;
    StageVisuals visuals;
    std::vector<StageModel> models;
    std::vector<Progress> progresses;
    std::vector<std::vector<ProgressMesh>> meshes;
    std::vector<std::vector<ProgressMeshPart>> parts;
    std::vector<std::vector<float>> partSpheres;
    std::vector<std::vector<ProgressMatrix>> matrices;
    std::vector<StageDraw> draws;
    EntryList entryList;
    StageBin bin;

    World() {
        const int modelCount = one_in(8) ? 1 : pick(2, 10);
        progresses.resize(modelCount);
        meshes.resize(modelCount);
        models.resize(modelCount);
        matrices.resize(modelCount);
        parts.reserve(4096);
        partSpheres.reserve(65536);
        for (int i = 0; i < modelCount; i++) {
            const int meshCount = one_in(10) ? 20 : pick(1, 5);
            meshes[i].resize(meshCount);
            for (ProgressMesh & mesh : meshes[i]) {
                memset(&mesh, 0, sizeof mesh);
                mesh.entry = one_in(6) ? NULL : (void *)&mesh;
                random_matrix(mesh.nodeMatrix.m, 0.3f, 10.0f);
                random_sphere(mesh.sphere, 10.0f);
                mesh.partCount = one_in(20) ? 70 : pick(0, 6);
                parts.emplace_back(mesh.partCount);
                for (ProgressMeshPart & part : parts.back()) {
                    memset(&part, 0, sizeof part);
                    part.partTextureIndex = pick(0, 5);
                    part.triangles = pick(1, 100);
                    part.firstIndex = pick(0, 1000);
                    if (!one_in(4)) {
                        partSpheres.emplace_back(4);
                        D3DVECTOR4 s;
                        random_sphere(s, 30.0f);
                        memcpy(partSpheres.back().data(), &s, sizeof s);
                        part.partSphere = partSpheres.back().data();
                    }
                }
                mesh.parts = parts.back().data();
                mesh.colouredEntry = one_in(3) ? (void *)&mesh.sphere : NULL;
            }
            Progress & progress = progresses[i];
            memset(&progress, 0, sizeof progress);
            progress.flags = (DWORD)((one_in(5) ? 0 : 0x08) | (one_in(2) ? 0x80 : 0) | (one_in(2) ? 0x20 : 0) |
                                     (one_in(8) ? 0x10 : 0) | (one_in(4) ? 0x40 : 0));
            matrices[i].assign(meshCount, ProgressMatrix());
            progress.matrices = matrices[i].data();
            progress.stage1Key = one_in(3) ? 0xFFFFFFFF : (UINT)pick(0, 9);
            progress.drawMode = one_in(12) ? 3 : one_in(2) ? 2 : 6;
            progress.entryList = one_in(15) ? NULL : &entryList;
            progress.meshes = meshes[i].data();
            progress.matrixCount = meshCount;
            memset(&models[i], 0, sizeof models[i]);
            models[i].lighting = one_in(2);
            models[i].progress = one_in(8) ? NULL : &progress;
        }
        const int groupCount = pick(1, 40);
        objects.resize(groupCount);
        size_t total = 0;
        for (int i = 0; i < groupCount; i++) {
            const int count = one_in(5) ? 0 : pick(1, 24);
            objects[i].resize(count);
            for (int k = 0; k < count; k++) {
                StageObject & object = objects[i][k];
                memset(&object, 0, sizeof object);
                random_matrix(object.matrix, 0.5f, 120.0f);
                if (k != 0 && one_in(4)) memcpy(object.matrix, objects[i][k - 1].matrix, sizeof object.matrix);   // ties
                if (one_in(300)) object.matrix[pick(12, 14)] = NAN;   // the order of fmin's arguments shows
                object.model = pick(0, modelCount - 1);
                object.type = one_in(2) ? pick(0, 3) : 1;
                object.modelValue_MAYBE = real(-1.0f, 1.0f);
            }
            total += count;
        }
        for (auto & group : objects) groups.push_back(StageObjectGroup{{group.data()}, (UINT)group.size()});
        visuals.groups.p = groups.data();
        visuals.regions.p = NULL;
        visuals.count = groupCount;
        draws.resize(total + 1);
        memset(&bin, 0, sizeof bin);
        bin.fileVisuals = &visuals;
        bin.models = models.data();
        bin.draws = draws.data();
        for (int k = 0; k < 5; k++) bin.progresses[0][k] = one_in(3) ? &progresses[pick(0, modelCount - 1)] : NULL;
    }
};

static void random_view() {
    g_top = g_matrixStack[0];
    random_matrix(g_top, 0.4f, 40.0f);
    g_top[14] = real(-20.0f, 160.0f);
    for (DWORD & word : g_stageRegions.visible) word = (DWORD)g_random() | (one_in(2) ? (DWORD)g_random() : 0);
    const float slope = real(0.4f, 1.4f);
    const float volume[4][2] = {{sqrtf(1 + slope * slope), slope * 0.6f},
                                {sqrtf(1 + slope * slope), -slope},
                                {sqrtf(1 + slope * slope), slope},
                                {sqrtf(1 + slope * slope), -slope * 0.6f}};
    memcpy(g_viewVolume, volume, sizeof volume);
    g_someMin = 1.0f;
    g_someMax = real(80.0f, 300.0f);
}

struct List {
    std::vector<StageObject *> objects;
    std::vector<uint32_t> depths, keys, slots;
    uint32_t nearest;
    bool tailRight;
    bool operator==(const List & other) const {
        return objects == other.objects && depths == other.depths && keys == other.keys && slots == other.slots &&
               nearest == other.nearest && tailRight && other.tailRight;
    }
};


static List read_list(StageBin & bin, float nearest) {
    List list;
    list.nearest = bits_of(nearest);
    StageDraw ** tail = &bin.drawList;
    for (StageDraw * draw = bin.drawList; draw != NULL; draw = draw->next) {
        list.objects.push_back(draw->object);
        list.depths.push_back(bits_of(draw->depth));
        list.keys.push_back(draw->key);
        list.slots.push_back((uint32_t)(draw - bin.draws));
        tail = &draw->next;
    }
    list.tailRight = bin.drawTail == tail && list.objects.size() == bin.drawCount;
    return list;
}

static void clear_draws(World & world) {
    memset(world.draws.data(), 0xCD, world.draws.size() * sizeof(StageDraw));
    world.bin.drawList = NULL;
    world.bin.drawCount = 12345;
}

// The job's matrices and mesh answers against the game's own text under the same matrix.
static unsigned long long g_checkedMeshes, g_checkedParts, g_hiddenMeshes, g_seenMeshes;
static void check_answers(World & world) {
    const Jet2ListJob & job = s_jet2Job;
    for (UINT n = 0; n < job.count; n++) {
        const Jet2ListEntry & entry = job.entries[n];
        CHECK(entry.object == world.bin.draws[n].object);
        PushMatrix();
        MultiMatrix(entry.object->matrix);
        CHECK(memcmp(g_top, entry.product, 64) == 0);
        Progress * progress = world.bin.models[entry.object->model].progress;
        CHECK(entry.meshes == progress->meshes && entry.flags == progress->flags && entry.drawMode == progress->drawMode);
        if (entry.answers != JET2_LIST_NO_ANSWERS) {
            for (UINT i = 0; i < entry.meshCount; i++) {
                const Jet2MeshAnswer & answer = job.answers[entry.answers + i];
                ProgressMesh * mesh = &progress->meshes[i];
                CHECK(answer.computed == (mesh->entry != NULL));
                if (!answer.computed) continue;
                g_checkedMeshes++;
                (answer.visible ? g_seenMeshes : g_hiddenMeshes)++;
                float * before = g_top;
                if (entry.drawMode == 2) {
                    CHECK((IsMeshVisible(progress->flags, mesh) != FALSE) == answer.visible);
                } else {
                    g_answers.clear();
                    DrawMesh4(progress, mesh);
                    CHECK(!g_answers.empty() && g_answers[0] == answer.visible);
                    CHECK(answer.parts_known == (answer.visible && mesh->partCount <= 64));
                    size_t next = 1;
                    if (answer.parts_known) {
                        for (UINT k = 0; k < mesh->partCount; k++) {
                            if (mesh->parts[k].partSphere == NULL) continue;
                            const unsigned bit = (k < 32 ? answer.parts_low >> k : answer.parts_high >> (k - 32)) & 1;
                            CHECK(next < g_answers.size() && g_answers[next] == (int)bit);
                            next++;
                            g_checkedParts++;
                        }
                        CHECK(next == g_answers.size());
                    }
                }
                CHECK(g_top == before);
            }
        }
        PopMatrix();
    }
}

enum Change { kNone, kMatrix, kMatrixSign, kRegions, kVolume, kNear, kFar, kStage, kForget, kChanges };

int main() {
    g_meshDrawFuncs[3] = mesh_function_3;
    g_meshDrawFuncs[6] = mesh_function_3;
    g_meshDrawFuncs[4] = mesh_function_4;
    std::thread worker([] { g_handOver.serve([](uint32_t) {}); });
    unsigned long long frames = 0, taken = 0, objects = 0, fromJobs = 0, testsMade = 0, testsSaved = 0, skipped = 0, staticSkipped = 0,
                       staticSaved = 0, staticLate = 0;
    for (int round = 0; round < 700; round++) {
        World world;
        World other;
        g_threaded = round % 7 != 0;
        s_jet2Stage = NULL;
        memset(&s_jet2Numbers, 0, sizeof s_jet2Numbers);
        s_jet2Reported = jet2_list_now_us() + (round == 0 ? 0 : 3600000000ull);   // no line zeroes the counters
        const unsigned filter = 0x1110;
        for (int frame = 0; frame < 8; frame++, frames++) {
            random_view();
            const Change change = frame >= 2 && one_in(3) ? (Change)pick(1, kChanges - 1) : kNone;
            if (change == kMatrixSign) g_top[3] = 0.0f;
            g_takes = one_in(3) ? 0 : 1;
            g_checking = one_in(8);
            g_draws = one_in(4) ? 0 : 1;
            g_statics = one_in(4) ? 0 : 1;
            g_answersOn = one_in(4) ? 0 : 1;
            g_skips = one_in(4) ? 0 : 1;
            const Jet2ListNumbers was = s_jet2Numbers;
            const StageBin * const jobStage = s_jet2Stage;   // of the last list asked for
            const bool expectJob = jobStage != NULL;
            // sometimes the job does not start before the static draws are over: they go on without it
            const bool held = g_threaded && expectJob && change != kForget && one_in(8);
            g_hold = held;
            g_patienceUs = held ? 0 : 10000000;
            jet2_list_begin(filter);
            CHECK(s_jet2Started == expectJob);
            if (change == kMatrix) g_top[pick(0, 15)] += 0.5f;
            if (change == kMatrixSign) g_top[3] = -0.0f;   // equal as floats, not in bits
            if (change == kRegions) g_stageRegions.visible[0] ^= 1;
            if (change == kVolume) g_viewVolume[pick(0, 3)][pick(0, 1)] += 0.25f;
            if (change == kNear) g_someMin += 0.5f;
            if (change == kFar) g_someMax += 0.5f;
            StageBin & bin = change == kStage ? other.bin : world.bin;
            if (change == kForget) jet2_list_forget(&world.bin);
            World & listed = change == kStage ? other : world;
            // DrawStatic and DrawTransparent, the camera's first passes, with the job still under way
            for (const Draw which : {kStatic, kTransparent}) {
                const bool wanted = s_jet2Started && s_jet2Job.staticsWanted;
                const bool same = jobStage == &bin && (change == kNone || change == kStage);
                const Jet2ListNumbers before = s_jet2Numbers;
                const Start start = random_start(listed.progresses);
                const std::vector<uint64_t> game = drawn(bin, which, false, start, listed.progresses);
                const size_t tests = g_answers.size();
                const std::vector<uint64_t> port = drawn(bin, which, true, start, listed.progresses);
                CHECK(port == game);
                const bool uses = wanted && same && (g_statics || g_checking);
                const bool late = s_jet2Numbers.static_late != before.static_late;
                CHECK(held || !late);
                staticLate += late;
                CHECK(late ? s_jet2Static == NULL : (s_jet2Static != NULL) == uses);
                CHECK((s_jet2Numbers.static_other != before.static_other) ==
                      (wanted && !same && (g_statics || g_checking)));
                if (!held) jet2_list_wait();
                unsigned hidden = 0;
                if (!held && uses && g_skips && !g_checking) {
                    for (UINT n = 0; n < s_jet2Job.staticsMade; n++) {
                        const Jet2ListEntry & entry = s_jet2Job.statics[n];
                        if (entry.object->type == (which == kStatic ? 0 : 3)) hidden += entry.hidden;
                    }
                }
                if (!late) CHECK(s_jet2Numbers.static_skipped - before.static_skipped == hidden);
                staticSkipped += s_jet2Numbers.static_skipped - before.static_skipped;
                CHECK(g_answers.size() <= tests);
                if (uses && !g_checking && (g_answersOn || g_skips)) staticSaved += tests - g_answers.size();
                else CHECK(g_answers.size() == tests);
                CHECK(jet2_known_meshes.count == 0);
                CHECK(s_jet2Numbers.differ_mesh == before.differ_mesh &&
                      s_jet2Numbers.differ_hidden == before.differ_hidden);
            }

            if (held) g_letGo.store(true, std::memory_order_release);
            g_hold = false;

            clear_draws(listed);
            float nearest = listed.bin.ListSortedOriginal();
            const List want = read_list(listed.bin, nearest);
            clear_draws(listed);
            const unsigned long long pushesWas = g_pushes;
            nearest = bin.ListSorted();
            const unsigned long long pushes = g_pushes - pushesWas;
            CHECK(read_list(bin, nearest) == want);

            CHECK(s_jet2Numbers.differ_list == was.differ_list);
            const bool took = s_jet2Numbers.lists != was.lists;
            const bool sameStage = jobStage == &bin;
            // (kStage asks for the other stage: a job made for that one is its answer)
            CHECK(took == (expectJob && sameStage && (change == kNone || change == kStage)));
            if (expectJob) {
                const bool forgot = change == kForget;
                const bool stageDiffers = !forgot && !sameStage;
                const bool compared = !forgot && sameStage;
                CHECK((s_jet2Numbers.not_started != was.not_started) == forgot);
                CHECK((s_jet2Numbers.other_stage != was.other_stage) == stageDiffers);
                CHECK((s_jet2Numbers.other_matrix != was.other_matrix) ==
                      (compared && (change == kMatrix || change == kMatrixSign)));
                CHECK((s_jet2Numbers.other_regions != was.other_regions) == (compared && change == kRegions));
                CHECK((s_jet2Numbers.other_volume != was.other_volume) ==
                      (compared && (change == kVolume || change == kNear || change == kFar)));
            }
            // the walk pushes a matrix an object; a list that is taken from the job pushes none
            const bool fromJob = took && g_takes && !g_checking;
            CHECK(pushes == (fromJob ? 0 : want.objects.size()));
            fromJobs += fromJob;
            if (took) {
                taken++;
                objects += s_jet2Job.count;
                CHECK(s_jet2Job.count == want.objects.size());
                CHECK(s_jet2Job.count == listed.bin.drawCount);
                // draws[] are in append order, and check_answers reads them
                check_answers(listed);
            }
            // DrawSorted of the list, sometimes after the view or the view volume changed: the same as the game's
            const Change later = one_in(6) ? (Change)pick(1, 6) : kNone;   // nothing, or a change of the inputs
            if (later == kMatrix) g_top[pick(0, 15)] += 0.5f;
            if (later == kMatrixSign) g_top[3] = bits_of(g_top[3]) == 0x80000000u ? 0.0f : -0.0f;
            if (later == kRegions) g_stageRegions.visible[0] ^= 1;   // (not an input of the draw)
            if (later == kVolume) g_viewVolume[pick(0, 3)][pick(0, 1)] += 0.25f;
            if (later == kNear) g_someMin += 0.5f;
            if (later == kFar) g_someMax += 0.5f;
            const Start start = random_start(listed.progresses);
            const std::vector<uint64_t> game = drawn(bin, kSorted, false, start, listed.progresses);
            const size_t tests = g_answers.size();
            const unsigned skippedWas = s_jet2Numbers.skipped;
            const std::vector<uint64_t> port = drawn(bin, kSorted, true, start, listed.progresses);
            CHECK(port == game);
            const bool uses = took && (g_draws || g_answersOn || g_skips || g_checking) &&
                              (later == kNone || later == kRegions);
            CHECK((s_jet2Drawn != NULL) == uses);
            // the objects left out are those the job found to draw nothing
            unsigned hidden = 0;
            if (uses && g_skips && !g_checking) {
                for (UINT n = 0; n < s_jet2Job.count; n++) hidden += s_jet2Job.entries[n].hidden;
            }
            CHECK(s_jet2Numbers.skipped - skippedWas == hidden);
            skipped += hidden;
            CHECK(g_answers.size() <= tests);
            if (uses && !g_checking && (g_answersOn || g_skips)) testsSaved += tests - g_answers.size();
            else CHECK(g_answers.size() == tests);
            testsMade += tests;
            CHECK(jet2_known_meshes.count == 0);
            CHECK(s_jet2Numbers.differ_matrix == was.differ_matrix && s_jet2Numbers.differ_mesh == was.differ_mesh &&
                  s_jet2Numbers.differ_hidden == was.differ_hidden);

            jet2_list_end();
            CHECK(!s_jet2Started);
        }
        // a job that no list asks for is waited for at the end, and none is started again until a list is asked for
        random_view();
        jet2_list_begin(filter);
        const bool started = s_jet2Started;
        jet2_list_end();
        if (started) {
            jet2_list_begin(filter);
            CHECK(!s_jet2Started);
            jet2_list_end();
        }
        // another pass's drawMany starts no job
        clear_draws(world);
        jet2_list_begin(filter);
        world.bin.ListSorted();
        jet2_list_end();
        jet2_list_begin(filter ^ 1);
        CHECK(!s_jet2Started);
        jet2_list_end();
        jet2_list_forget(&world.bin);
        CHECK(s_jet2Stage != &world.bin);
    }
    g_handOver.stop();
    worker.join();
    printf("stage list: %llu draws of %llu had a job's list (%llu took it), %llu objects, %llu meshes (%llu hidden) "
           "and %llu parts as the game's tests answer\n",
           taken, frames, fromJobs, objects, g_checkedMeshes, g_hiddenMeshes, g_checkedParts);
    CHECK(taken > frames / 3);
    CHECK(fromJobs > frames / 5);
    CHECK(testsSaved > testsMade / 4);
    printf("stage list: the draws made %llu sphere tests less of %llu, and left out %llu objects\n", testsSaved,
           testsMade, skipped);
    CHECK(skipped > 1000);
    printf("stage list: the static draws made %llu sphere tests less, and left out %llu objects (%llu went on late)\n",
           staticSaved, staticSkipped, staticLate);
    CHECK(staticLate > 100);
    CHECK(staticSkipped > 1000 && staticSaved > 10000);
    CHECK(objects > 10000);
    CHECK(g_hiddenMeshes > 1000 && g_seenMeshes > 1000 && g_checkedParts > 1000);
    CHECK(g_reportedLines > 0);
    if (g_failures) {
        printf("FAIL: %d checks\n", g_failures);
        return 1;
    }
    printf("stage list: PASS\n");
    return 0;
}
