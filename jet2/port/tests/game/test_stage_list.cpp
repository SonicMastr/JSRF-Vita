// The stage's sorted list made by a job (game/stage_list.h, M35) against the game's own code, over random stages,
// matrices and regions. The game's functions are compiled from its text twice, without the edits of
// game/stage_list_patches.py (original_*.inc) and with them (patched_*.inc), written by test_stage_list.py into a folder
// outside the repository. The job runs on a thread of its own through the port's hand-over (game/stage_list_worker.h),
// or in place as without a fourth core. The matrix stack is engine/MatrixStack.cpp's: its sums are
// engine/matrix_ops.h's, which the assembly test (asm_diff/MatrixStack_test.cpp) holds to the game's assembly.
//
// With the meshes' boxes (M68, game/mesh_boxes.h) the port draws less than the game. What it draws is then held to a
// third run: the game's own text, where a mesh the port did not draw is left out only if its box is wholly outside the
// view under the matrix the mesh is drawn with (engine/view_box.h, which test_view_box.cpp holds to the eight corners).
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <array>
#include <atomic>
#include <chrono>
#include <map>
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
struct Record {                          // one draw in g_draw
    size_t at, length;
    const void * entry;
    float matrix[16];
    bool backdrop;
};
static std::vector<Record> g_records;
static bool g_backdrop;
static DWORD g_materials[17];            // the specular colour of texture -1 to 15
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
    int GetMaterialPart(int index, UINT what, DWORD * out) {
        if (what != 0x20 || index < -1 || index > 15) abort();
        memset(out, 0, 5 * sizeof *out);
        out[1] = g_materials[index + 1];
        return 0;
    }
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
struct MeshDescription {
    BYTE * vertices;
    UINT vertexCount;
    DWORD flags;
    UINT stride;
};
struct ProgressNode {
    MeshDescription * model;
};
struct Progress;
struct Motion;
struct EntryList {
    void DrawEntryRange(void * entry, DWORD triangles, DWORD firstIndex) {
        Record record;
        record.at = g_draw.size();
        record.entry = entry;
        memcpy(record.matrix, g_top, sizeof record.matrix);
        record.backdrop = g_backdrop;
        note(0x400);
        note((uintptr_t)entry);
        note(triangles);
        note(firstIndex);
        note_matrix(g_top);
        note_device();
        record.length = g_draw.size() - record.at;
        g_records.push_back(record);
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
static int g_checking;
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
static int g_boxesOn = 1;
extern "C" int jet2_list_boxes(void) { return g_boxesOn; }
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
static void HostBackdrop(int on) {
    g_draw.push_back(0x700 + on);
    g_backdrop = on != 0;
}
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
// The mesh function calls of one draw that drew something, by the mesh and the matrix it was drawn with; and, for the
// expected run, how many of each to leave out.
using CallKey = std::pair<const void *, std::array<uint32_t, 16>>;
static std::map<CallKey, int> g_calls;
static std::map<CallKey, int> * g_cull;
static CallKey call_key(const void * entry, const float * matrix) {
    CallKey key;
    key.first = entry;
    memcpy(key.second.data(), matrix, 64);
    return key;
}
static void count_call(size_t recordsWere) {
    if (g_records.size() > recordsWere) g_calls[call_key(g_records[recordsWere].entry, g_records[recordsWere].matrix)]++;
}
static bool outside_its_box(const void * entry, const float * matrix);
static bool left_out(const ProgressMesh * mesh, const float * drawn) {
    if (g_cull == NULL) return false;
    const auto found = g_cull->find(call_key(mesh->entry, drawn));
    if (found == g_cull->end() || found->second <= 0 || !outside_its_box(mesh->entry, drawn)) return false;
    found->second--;
    return true;
}
static void mesh_function_3(Progress * progress, ProgressMesh * mesh) {
    if (left_out(mesh, g_top)) return;
    const size_t recordsWere = g_records.size();
    if (!(g_patchedMeshes ? IsMeshVisiblePatched(progress->flags, mesh) : IsMeshVisible(progress->flags, mesh))) return;
    for (UINT i = 0; i < mesh->partCount; i++) {
        note(bits_of(progress->stage1AlphaOffset));   // DrawMesh3's case 4 reads it
        progress->entryList->DrawEntryRange(mesh->entry, mesh->parts[i].triangles, mesh->parts[i].firstIndex);
        g_objectCount++;
    }
    count_call(recordsWere);
}
static void mesh_function_4(Progress * progress, ProgressMesh * mesh) {
    PushMatrix();   // the matrix DrawMesh4 draws with
    SetTranslateTransformedCoord(mesh->nodeMatrix.m);
    const bool out = left_out(mesh, g_top);
    PopMatrix();
    if (out) return;
    const size_t recordsWere = g_records.size();
    if (g_patchedMeshes) DrawMesh4Patched(progress, mesh);
    else DrawMesh4(progress, mesh);
    count_call(recordsWere);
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
struct Drawn {
    std::vector<uint64_t> words;
    std::vector<Record> records;
    UINT parts;   // g_objectCount
};
static Drawn drawn(StageBin & bin, Draw draw, bool patched, const Start & start,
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
    g_records.clear();
    g_calls.clear();
    g_backdrop = false;
    g_answers.clear();
    g_patchedMeshes = patched;
    float * const top = g_top;
    if (draw == kSorted) patched ? bin.DrawSorted() : bin.DrawSortedOriginal();
    else if (draw == kStatic) patched ? bin.DrawStatic() : bin.DrawStaticOriginal();
    else patched ? bin.DrawTransparent() : bin.DrawTransparentOriginal();
    CHECK(g_top == top);
    note(g_lighting);
    note(g_specularEnable);
    note(g_texIndexPerStage[0]);
    note(g_texIndexPerStage[1]);
    note(g_textureOps[1]);
    note(g_fogEnable);
    note(g_alphaBlendEnabled);
    note_device();
    for (const Progress & progress : progresses) note(bits_of(progress.stage1AlphaOffset));
    return Drawn{g_draw, g_records, g_objectCount};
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

// The materials of the parts' textures, some of which move their texture (mode 7 in the specular colour).
static void random_materials() {
    for (DWORD & colour : g_materials) {
        const DWORD still[] = {0, 0x808080, 0xFFFFFF, 0xFF0000, 0x101010, 0x3F2000};
        colour = one_in(12) ? (one_in(2) ? 0x070000 : 0x2F1234) : still[pick(0, 5)];
    }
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
    std::vector<std::vector<MeshDescription>> descriptions;
    std::vector<std::vector<ProgressNode>> nodes;
    std::vector<std::vector<std::vector<BYTE>>> vertices;
    std::vector<StageDraw> draws;
    EntryList entryList;
    StageBin bin;

    World() {
        const int modelCount = one_in(8) ? 1 : pick(2, 10);
        progresses.resize(modelCount);
        meshes.resize(modelCount);
        models.resize(modelCount);
        matrices.resize(modelCount);
        descriptions.resize(modelCount);
        nodes.resize(modelCount);
        vertices.resize(modelCount);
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
                    part.texture = pick(-1, 15);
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
                                     (one_in(8) ? 0x10 : 0) | (one_in(6) ? 0x40 : 0) | (one_in(10) ? 0x02 : 0));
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
            make_boxes(i);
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
    ~World() {
        for (Progress & progress : progresses) jet2_list_boxes_forget(&progress);
    }

    // New vertices for model i's meshes, around where their spheres are and often reaching less far, and their boxes as
    // StageBin::LoadModelSet has them made.
    void make_boxes(int i) {
        const size_t meshCount = meshes[i].size();
        descriptions[i].assign(meshCount, MeshDescription());
        nodes[i].assign(meshCount, ProgressNode());
        vertices[i].assign(meshCount, std::vector<BYTE>());
        const bool away = one_in(8);   // a model all of whose boxes are out of view wherever its objects stand
        for (size_t k = 0; k < meshCount; k++) {
            const ProgressMesh & mesh = meshes[i][k];
            float centre[3] = {mesh.sphere.x + real(-20.0f, 20.0f), mesh.sphere.y + real(-20.0f, 20.0f),
                               mesh.sphere.z + real(-20.0f, 20.0f)};
            if (away) centre[2] -= 1000.0f;
            const float half = real(0.0f, 6.0f);
            MeshDescription & d = descriptions[i][k];
            d.vertexCount = one_in(15) ? 0 : pick(1, 12);
            d.stride = one_in(2) ? 20 : 32;
            d.flags = one_in(10) ? (one_in(2) ? 0x116 : 0x104) : 0x102;
            vertices[i][k].assign(d.vertexCount * d.stride + 1, 0x5A);
            d.vertices = vertices[i][k].data();
            for (UINT v = 0; v < d.vertexCount; v++) {
                const float position[3] = {centre[0] + real(-half, half), centre[1] + real(-half, half),
                                           centre[2] + real(-half, half)};
                memcpy(d.vertices + v * d.stride, position, sizeof position);
            }
            nodes[i][k].model = mesh.entry == NULL && one_in(2) ? NULL : &d;
        }
        jet2_list_boxes_keep(&progresses[i], nodes[i].data());
    }
};

// --- what the boxes may leave out, worked out here from the game's records ---

static const World * g_world;   // the one being drawn

static bool draws_a_point(const ProgressMesh & mesh) {
    for (UINT i = 0; i < mesh.partCount; i++) {
        const DWORD specular = g_materials[mesh.parts[i].texture + 1];
        const DWORD colour = specular & 0xFFFFFF;
        if (colour != 0xFFFFFF && colour != 0xFF0000 && ((specular >> 16) & 7) == 7) return true;
    }
    return false;
}

// The box of mesh k of the model, if it is to have one.
static bool box_of(const World & world, size_t model, size_t k, engine::Box * box) {
    const Progress & progress = world.progresses[model];
    if (progress.flags & 0x42) return false;
    if (progress.drawMode == 2 && draws_a_point(world.meshes[model][k])) return false;
    return jet2::boxes::mesh_box(world.nodes[model][k].model, box);
}

// Whether the mesh of entry has a box that is outside the view under the matrix.
static bool outside_its_box(const void * entry, const float * matrix) {
    const World & world = *g_world;
    for (size_t i = 0; i < world.meshes.size(); i++) {
        const ProgressMesh * first = world.meshes[i].data();
        for (size_t k = 0; k < world.meshes[i].size(); k++) {
            if (entry != (const void *)&first[k]) continue;
            const Progress & progress = world.progresses[i];
            const bool tested = progress.drawMode == 6 || (progress.drawMode == 2 && (progress.flags & 0x08));
            engine::Box box;
            return tested && box_of(world, i, k, &box) &&
                   engine::box_outside(box, matrix, g_viewVolume, g_someMin, g_someMax);
        }
    }
    return false;
}

static unsigned long long g_removedDraws;

struct Compared {
    Drawn port;
    size_t gameTests, portTests;   // sphere tests made
};

// The game's draw, the port's, and the game's without the meshes the port left out for their boxes: the port's is that
// last one, word for word. Where the job tests no boxes it is the game's own.
static Compared compare(const World & world, StageBin & bin, Draw draw, const Start & start,
                        std::vector<Progress> & progresses, bool boxes) {
    g_world = &world;
    Compared out;
    const Drawn game = drawn(bin, draw, false, start, progresses);
    out.gameTests = g_answers.size();
    std::map<CallKey, int> cull = g_calls;
    out.port = drawn(bin, draw, true, start, progresses);
    out.portTests = g_answers.size();
    for (const auto & call : g_calls) cull[call.first] -= call.second;
    if (!boxes) {
        CHECK(out.port.words == game.words && out.port.parts == game.parts);
        return out;
    }
    g_cull = &cull;
    const Drawn expected = drawn(bin, draw, false, start, progresses);
    g_cull = NULL;
    CHECK(out.port.words == expected.words && out.port.parts == expected.parts);
    g_removedDraws += game.records.size() - out.port.records.size();
    return out;
}

// Whether the port drew a mesh its box says is outside.
static bool drew_outside(const Drawn & port) {
    for (const Record & record : port.records) {
        if (!record.backdrop && outside_its_box(record.entry, record.matrix)) return true;
    }
    return false;
}

// Whether the job had answers for every object it listed whose meshes it tests (there is room for so many only).
static bool all_answered(const World & world, const Jet2ListEntry * entries, UINT count) {
    for (UINT n = 0; n < count; n++) {
        const Progress * progress = world.bin.models[entries[n].object->model].progress;
        if (entries[n].answers == JET2_LIST_NO_ANSWERS && progress->entryList != NULL &&
            (progress->drawMode == 2 || progress->drawMode == 6)) {
            return false;
        }
    }
    return true;
}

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
static unsigned long long g_checkedMeshes, g_checkedParts, g_hiddenMeshes, g_seenMeshes, g_boxedMeshes,
    g_boxHiddenObjects, g_boxHiddenChecked;
struct BoxCounts {
    UINT meshes, parts, boxless;
};

// One object's answers, with its matrix on top of the stack.
static void check_entry(World & world, const Jet2ListEntry & entry, BoxCounts & counts) {
    Progress * progress = world.bin.models[entry.object->model].progress;
    CHECK(entry.meshes == progress->meshes && entry.flags == progress->flags && entry.drawMode == progress->drawMode);
    if (entry.answers == JET2_LIST_NO_ANSWERS) return;
    const size_t model = (size_t)(progress - world.progresses.data());
    const bool boxes = s_jet2Job.in.boxes != 0;
    UINT boxed = 0, visible = 0;
    for (UINT i = 0; i < entry.meshCount; i++) {
        const Jet2MeshAnswer & answer = s_jet2Job.answers[entry.answers + i];
        ProgressMesh * mesh = &progress->meshes[i];
        CHECK(answer.computed == (mesh->entry != NULL));
        if (!answer.computed) continue;
        g_checkedMeshes++;
        float * before = g_top;
        bool seen;
        float drawn[16];
        UINT partDraws = mesh->partCount;
        memcpy(drawn, g_top, sizeof drawn);
        if (entry.drawMode == 2) {
            seen = IsMeshVisible(progress->flags, mesh) != FALSE;
        } else {
            g_answers.clear();
            DrawMesh4(progress, mesh);
            CHECK(!g_answers.empty());
            seen = !g_answers.empty() && g_answers[0];
            PushMatrix();   // the matrix DrawMesh4 draws with
            SetTranslateTransformedCoord(mesh->nodeMatrix.m);
            memcpy(drawn, g_top, sizeof drawn);
            PopMatrix();
            CHECK(answer.parts_known == (seen && mesh->partCount <= 64));
            size_t next = 1;
            if (answer.parts_known) {
                partDraws = 0;
                for (UINT k = 0; k < mesh->partCount; k++) {
                    if (mesh->parts[k].partSphere == NULL) {
                        partDraws++;
                        continue;
                    }
                    const unsigned bit = (k < 32 ? answer.parts_low >> k : answer.parts_high >> (k - 32)) & 1;
                    CHECK(next < g_answers.size() && g_answers[next] == (int)bit);
                    partDraws += bit;
                    next++;
                    g_checkedParts++;
                }
                CHECK(next == g_answers.size());
            }
        }
        CHECK(g_top == before);
        const bool tested = boxes && seen && (entry.drawMode == 6 || (entry.flags & 0x08));
        engine::Box box;
        const bool has = tested && box_of(world, model, i, &box);
        const bool outside = has && engine::box_outside(box, drawn, g_viewVolume, g_someMin, g_someMax);
        CHECK(answer.boxed == outside);
        CHECK(answer.visible == (seen && !outside));
        (answer.visible ? g_seenMeshes : g_hiddenMeshes)++;
        visible += answer.visible;
        boxed += outside;
        counts.boxless += tested && !has;
        if (outside) {
            counts.meshes++;
            counts.parts += partDraws;
        }
    }
    CHECK(entry.boxed == boxed);
    CHECK(entry.hidden == (visible == 0 && !(entry.flags & 0x10)));
    g_boxedMeshes += boxed;
    g_boxHiddenObjects += entry.hidden && boxed != 0;
    g_boxHiddenChecked += entry.hidden && boxed != 0 && g_checking;
}

static void check_answers(World & world) {
    const Jet2ListJob & job = s_jet2Job;
    BoxCounts counts = {0, 0, 0};
    for (UINT n = 0; n < job.staticsMade; n++) check_entry(world, job.statics[n], counts);
    for (UINT n = 0; n < job.count; n++) {
        const Jet2ListEntry & entry = job.entries[n];
        CHECK(entry.object == world.bin.draws[n].object);
        PushMatrix();
        MultiMatrix(entry.object->matrix);
        CHECK(memcmp(g_top, entry.product, 64) == 0);
        check_entry(world, entry, counts);
        PopMatrix();
    }
    CHECK(job.boxedMeshes == counts.meshes && job.boxedParts == counts.parts && job.boxlessMeshes == counts.boxless);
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
        random_materials();
        World world;
        World other;
        g_threaded = round % 7 != 0;
        s_jet2Stage = NULL;
        memset(&s_jet2Numbers, 0, sizeof s_jet2Numbers);
        s_jet2Reported = jet2_list_now_us() + (round == 0 ? 0 : 3600000000ull);   // no line zeroes the counters
        const unsigned filter = 0x1110;
        for (int frame = 0; frame < 8; frame++, frames++) {
            random_view();
            g_boxesOn = !one_in(5);
            if (frame >= 2 && one_in(8)) {   // a model set is loaded: a new model at an old one's address
                jet2_list_forget(&world.bin);
                const int model = pick(0, (int)world.progresses.size() - 1);
                jet2_list_boxes_forget(&world.progresses[model]);
                world.make_boxes(model);
            }
            const Change change = frame >= 2 && one_in(3) ? (Change)pick(1, kChanges - 1) : kNone;
            if (change == kMatrixSign) g_top[3] = 0.0f;
            g_checking = one_in(8);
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
                const bool wanted = s_jet2Started;
                const bool same = jobStage == &bin && (change == kNone || change == kStage);
                const Jet2ListNumbers before = s_jet2Numbers;
                const Start start = random_start(listed.progresses);
                const bool uses = wanted && same;
                const bool boxes = uses && !g_checking && s_jet2Job.in.boxes;
                const Compared run = compare(listed, bin, which, start, listed.progresses, boxes);
                const bool late = s_jet2Numbers.static_late != before.static_late;
                CHECK(held || !late);
                staticLate += late;
                CHECK(late ? s_jet2Static == NULL : (s_jet2Static != NULL) == uses);
                CHECK((s_jet2Numbers.static_other != before.static_other) == (wanted && !same));
                if (!held) jet2_list_wait();
                if (boxes && !late && !held && all_answered(listed, s_jet2Job.statics, s_jet2Job.staticsMade)) {
                    CHECK(!drew_outside(run.port));
                }
                unsigned hidden = 0;
                if (!held && uses && !g_checking) {
                    for (UINT n = 0; n < s_jet2Job.staticsMade; n++) {
                        const Jet2ListEntry & entry = s_jet2Job.statics[n];
                        if (entry.object->type == (which == kStatic ? 0 : 3)) hidden += entry.hidden;
                    }
                }
                if (!late) CHECK(s_jet2Numbers.static_skipped - before.static_skipped == hidden);
                staticSkipped += s_jet2Numbers.static_skipped - before.static_skipped;
                CHECK(run.portTests <= run.gameTests);
                if (uses && !g_checking) staticSaved += run.gameTests - run.portTests;
                else CHECK(run.portTests == run.gameTests);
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
            const bool fromJob = took && !g_checking;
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
            const unsigned skippedWas = s_jet2Numbers.skipped;
            const bool uses = took && (later == kNone || later == kRegions);
            const bool boxes = uses && !g_checking && s_jet2Job.in.boxes;
            const Compared run = compare(listed, bin, kSorted, start, listed.progresses, boxes);
            if (boxes && all_answered(listed, s_jet2Job.entries, s_jet2Job.count)) CHECK(!drew_outside(run.port));
            CHECK((s_jet2Drawn != NULL) == uses);
            // the objects left out are those the job found to draw nothing
            unsigned hidden = 0;
            if (uses && !g_checking) {
                for (UINT n = 0; n < s_jet2Job.count; n++) hidden += s_jet2Job.entries[n].hidden;
            }
            CHECK(s_jet2Numbers.skipped - skippedWas == hidden);
            skipped += hidden;
            CHECK(run.portTests <= run.gameTests);
            if (uses && !g_checking) testsSaved += run.gameTests - run.portTests;
            else CHECK(run.portTests == run.gameTests);
            testsMade += run.gameTests;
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
    CHECK(s_jet2Boxes.size() == 0);   // every model that went took its boxes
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
    printf("stage list: boxes hid %llu meshes (%llu objects only by them, %llu while checking), %llu draws less\n",
           g_boxedMeshes, g_boxHiddenObjects, g_boxHiddenChecked, g_removedDraws);
    CHECK(g_boxedMeshes > 1000 && g_removedDraws > 1000 && g_boxHiddenObjects > 100 && g_boxHiddenChecked > 10);
    CHECK(g_reportedLines > 0);
    if (g_failures) {
        printf("FAIL: %d checks\n", g_failures);
        return 1;
    }
    printf("stage list: PASS\n");
    return 0;
}
