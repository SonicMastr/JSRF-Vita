// M73 (game/pickup_repeat_game.h): the walk that notes a pickup's meshes says the meshes and matrices that the game's
// own Progress::Draw draws, the outlines too, keeps the model's matrices as it does, and jet2_pickup_draw() does what
// the port's plan says. Progress::Draw, DrawMode0, DrawMode2, DrawFlat and DrawMeshes are the game's (progress.inc,
// written by test_pickup_repeat.py); everything they call is stood in for here.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <string>
#include <vector>

typedef uint32_t DWORD, UINT, BOOL;
#define TRUE 1
#define FALSE 0

struct Motion {
    int meshes_differ;   // a mesh's matrix is told by this motion and the frame
};
struct BufferEntry {
    int unused;
};
struct ProgressMesh {
    void * entry;
    BufferEntry * colouredEntry;   // its outline
    UINT partCount;
    BOOL seen;
    float offset;
};
struct ProgressMatrix {
    float m[16];
};

static float s_current[16];                    // the matrix stack's top
static std::vector<std::vector<float>> s_stack;
static std::vector<std::string> s_log;         // the meshes drawn: index, matrix

static void PushMatrix() { s_stack.emplace_back(s_current, s_current + 16); }
static void PopMatrix() {
    memcpy(s_current, s_stack.back().data(), sizeof s_current);
    s_stack.pop_back();
}
static void StoreMatrix(float * out) { memcpy(out, s_current, sizeof s_current); }
static void LoadMatrix(const float * m) { memcpy(s_current, m, sizeof s_current); }
static void SetTranslate(const float * v) { memcpy(s_current + 12, v, 3 * sizeof v[0]); }
static void v4Copy(float * out, const float * v) { memcpy(out, v, 4 * sizeof v[0]); }

struct Progress;
static void DrawAnimated(Progress * drawer, ProgressMesh * root, Motion * anim, float time, int kind);

struct CVertexShader {
    int SelectShader() { return -1; }
    void SetShaderConstant(int, const void *, int) {}
    void ClearShaderHandle() {}
};
struct CMusashi {
    CVertexShader * plainShaders_MAYBE[8];
};
static CMusashi * g_lpMusashi;
struct Interface {
    void setLighting(int) {}
    void setTexCoordIndex(int, int) {}
    void setTextureByIndex(int, int) {}
    void SetCullMode(int) {}
};
static Interface s_interface;
static Interface * g_pMGameGLInterface = &s_interface;
static BOOL g_lighting;
static int g_texIndexPerStage[4] = {-1, -1, -1, -1};

struct Perf {
    UINT frameTriangleCnt, drawCallCount;
};
static Perf s_perf;
static Perf * g_perfCounters = &s_perf;
UINT g_objectCount;

struct EntryList {
    void DrawBufferEntry(BufferEntry * entry);
};

struct Progress {
    EntryList * entryList;
    ProgressMesh * meshes;
    ProgressMesh * secondMesh;
    int drawMode;
    UINT matrixCount;
    ProgressMatrix * matrices;
    DWORD flags;
    float stage1AlphaOffset, height;
    virtual void Draw(Motion * anim, float frame);
    void DrawMode0(Motion * anim, float frame);
    void DrawMode2(Motion * anim, float frame);
    void DrawMeshes(ProgressMesh * mesh, int function);
    void DrawFlat(ProgressMesh * meshes, ProgressMesh * secondMesh_MAYBE);
    void Animate(Motion *, float) {}
};
// a class of the game that draws itself another way: not taken
struct OtherProgress : Progress {
    void Draw(Motion *, float) override { s_log.push_back("other"); }
};

static BOOL IsMeshVisible(DWORD, ProgressMesh * mesh) { return mesh->seen; }

static void real_mesh(Progress * progress, ProgressMesh * mesh) {
    if (!IsMeshVisible(progress->flags, mesh) || mesh->partCount == 0) return;
    std::string line = std::to_string(mesh - progress->meshes);
    for (float f : s_current) line += " " + std::to_string(f);
    s_log.push_back(line);
    g_objectCount += mesh->partCount;
    s_perf.drawCallCount += mesh->partCount;
    s_perf.frameTriangleCnt += 10 * mesh->partCount;
}
static BufferEntry s_outlines[6];   // of the meshes, by index
void EntryList::DrawBufferEntry(BufferEntry * entry) {
    std::string line = "outline " + std::to_string(entry - s_outlines);
    for (float f : s_current) line += " " + std::to_string(f);
    s_log.push_back(line);
    s_perf.drawCallCount++;
    s_perf.frameTriangleCnt += 7;
}
static void (* g_meshDrawFuncs[7])(Progress *, ProgressMesh *) = {real_mesh, real_mesh, 0, real_mesh,
                                                                   real_mesh, real_mesh, real_mesh};

// The walk of a motion: each mesh at its own matrix, made of the frame and the mesh's place.
static void DrawAnimated(Progress * drawer, ProgressMesh * root, Motion * anim, float time, int kind) {
    for (UINT i = 0; i < drawer->matrixCount; i++) {
        if (root[i].entry == 0) continue;
        PushMatrix();
        for (int k = 0; k < 16; k++) s_current[k] += time + root[i].offset + (anim->meshes_differ ? 1.0f * i : 0.0f);
        StoreMatrix(drawer->matrices[i].m);
        g_meshDrawFuncs[kind](drawer, &root[i]);
        PopMatrix();
    }
}

static void (Progress::* g_progressDrawFuncs[4])(Motion *, float) = {&Progress::DrawMode0, &Progress::DrawMode0,
                                                                     &Progress::DrawMode2, &Progress::DrawMode2};

#include "progress.inc"

#include "pickup_repeat_game.h"

// ---- the port's side, stood in for ----------------------------------------------------------------------------------

static int s_on = 1, s_plan = JET2_PICKUP_DRAW;
static std::vector<std::string> s_port;
static Jet2PickupObject s_seen;
extern "C" int jet2_pickup_list_begin(void) {
    s_port.push_back("begin");
    return s_on;
}
extern "C" void jet2_pickup_other(void) { s_port.push_back("other"); }
extern "C" int jet2_pickup_plan(const Jet2PickupObject * object, Jet2PickupCounts * repeated) {
    s_seen = *object;
    s_port.push_back("plan " + std::to_string(object->meshes));
    if (s_plan == JET2_PICKUP_REPEATED) *repeated = {40, 4, 4};
    return s_plan;
}
extern "C" void jet2_pickup_drawn(int plan, const Jet2PickupObject *, const Jet2PickupCounts * made) {
    s_port.push_back("drawn " + std::to_string(plan) + " " + std::to_string(made->triangles) + " " +
                     std::to_string(made->draws) + " " + std::to_string(made->objects));
}

// ---- the tests ------------------------------------------------------------------------------------------------------

static int s_failures;
#define CHECK(condition) \
    do { \
        if (!(condition)) { \
            s_failures++; \
            printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        } \
    } while (0)

constexpr UINT kMeshes = 6;
static ProgressMesh s_meshes[kMeshes];
static ProgressMatrix s_matrices[kMeshes];
static EntryList s_entry;

static void set_model(Progress & model, unsigned seed) {
    srand(seed);
    model.entryList = &s_entry;
    model.meshes = s_meshes;
    model.matrixCount = 1 + rand() % kMeshes;
    model.matrices = s_matrices;
    model.drawMode = rand() % 2 ? 0 : 2;
    model.flags = (rand() % 2 ? 1u : 0u) | (rand() % 2 ? 8u : 0u) | (rand() % 2 ? 0x10u : 0u);
    model.secondMesh = 0;
    model.height = static_cast<float>(1 + rand() % 9);
    model.stage1AlphaOffset = static_cast<float>(rand() % 4);
    for (ProgressMesh & mesh : s_meshes) {
        mesh.entry = rand() % 4 ? &s_entry : 0;
        mesh.partCount = rand() % 3;
        mesh.seen = rand() % 4 != 0;
        mesh.offset = static_cast<float>(rand() % 100);
        mesh.colouredEntry = rand() % 4 ? &s_outlines[&mesh - s_meshes] : 0;
    }
    memset(s_matrices, 0, sizeof s_matrices);
}

static std::string matrices() { return std::string(reinterpret_cast<const char *>(s_matrices), sizeof s_matrices); }

static std::vector<std::string> noted(const Progress & model) {
    std::vector<std::string> lines;
    for (uint32_t i = 0; i < jet2_pickup_object.meshes && i < JET2_PICKUP_MESHES; i++) {
        const void * what = jet2_pickup_object.mesh[i];
        const bool outline = what >= s_outlines && what < s_outlines + kMeshes;
        std::string line = outline ? "outline " + std::to_string(static_cast<const BufferEntry *>(what) - s_outlines)
                                   : std::to_string(static_cast<const ProgressMesh *>(what) - model.meshes);
        for (float f : jet2_pickup_object.world[i]) line += " " + std::to_string(f);
        lines.push_back(line);
    }
    return lines;
}

int main() {
    Progress model;
    Motion motion{1};
    for (unsigned seed = 0; seed < 400; seed++) {
        set_model(model, seed);
        for (int k = 0; k < 16; k++) s_current[k] = static_cast<float>(seed + k);
        const float before[1] = {s_current[5]};
        Motion * anim = seed % 3 ? &motion : 0;
        const float frame = static_cast<float>(seed % 7);
        CHECK(jet2_pickup_takes(&model));

        s_log.clear();
        g_lighting = seed % 2;
        model.Draw(anim, frame);
        const std::vector<std::string> drawn = s_log;
        const std::string drawn_matrices = matrices();
        CHECK(s_current[5] == before[0]);

        memset(s_matrices, 0, sizeof s_matrices);
        s_log.clear();
        jet2_pickup_object.meshes = 0;
        jet2_pickup_walk(&model, anim, frame);
        CHECK(s_log.empty());
        const size_t kept = drawn.size() < JET2_PICKUP_MESHES ? drawn.size() : JET2_PICKUP_MESHES;
        CHECK(noted(model) == std::vector<std::string>(drawn.begin(), drawn.begin() + kept));
        CHECK(matrices() == drawn_matrices);
        CHECK(jet2_pickup_object.meshes == drawn.size());
        CHECK(g_meshDrawFuncs[1] == &real_mesh);
        CHECK(g_meshDrawFuncs[3] == &real_mesh);
        CHECK(s_current[5] == before[0]);
        CHECK(s_stack.empty());
    }

    set_model(model, 1);
    model.drawMode = 0;
    model.flags = 0;
    CHECK(jet2_pickup_takes(&model));
    model.flags = 0x10;   // with outlines, as the spray cans
    CHECK(jet2_pickup_takes(&model));
    model.flags = 0x40;
    CHECK(!jet2_pickup_takes(&model));
    model.flags = 0;
    for (int mode : {1, 3, 4, 5}) {
        model.drawMode = mode;
        CHECK(!jet2_pickup_takes(&model));
    }
    model.drawMode = 2;
    model.entryList = 0;
    CHECK(!jet2_pickup_takes(&model));
    CHECK(!jet2_pickup_takes(0));
    OtherProgress other;
    set_model(other, 1);
    CHECK(!jet2_pickup_takes(&other));

    // jet2_pickup_draw: what the port's plan says
    set_model(model, 3);
    model.drawMode = 2;
    model.flags = 0;
    for (ProgressMesh & mesh : s_meshes) {
        mesh.entry = &s_entry;
        mesh.partCount = 1;
        mesh.seen = TRUE;
    }
    model.matrixCount = 2;
    s_on = 1;
    s_plan = JET2_PICKUP_DRAW;
    jet2_pickup_begin();
    s_port.clear();
    s_log.clear();
    g_objectCount = 100;
    s_perf = {1000, 10};
    jet2_pickup_draw(&model, &motion, 0.0f);
    CHECK(s_port == std::vector<std::string>{"plan 2"});
    CHECK(s_log.size() == 2);
    CHECK(s_seen.model == &model);
    CHECK(s_seen.motion == &motion);
    uint32_t light;
    memcpy(&light, &model.stage1AlphaOffset, sizeof light);
    CHECK(s_seen.light == light);

    s_plan = JET2_PICKUP_REPEATED;
    s_log.clear();
    g_objectCount = 100;
    s_perf = {1000, 10};
    jet2_pickup_draw(&model, &motion, 0.0f);
    CHECK(s_log.empty());
    CHECK(g_objectCount == 104);
    CHECK(s_perf.frameTriangleCnt == 1040 && s_perf.drawCallCount == 14);

    for (int plan : {JET2_PICKUP_KEEP, JET2_PICKUP_COMPARE}) {
        s_plan = plan;
        s_port.clear();
        s_log.clear();
        g_objectCount = 100;
        s_perf = {1000, 10};
        jet2_pickup_draw(&model, &motion, 0.0f);
        CHECK(s_log.size() == 2);
        CHECK(s_port == (std::vector<std::string>{"plan 2", "drawn " + std::to_string(plan) + " 20 2 2"}));
    }

    s_port.clear();
    s_log.clear();
    jet2_pickup_draw(&other, 0, 0.0f);
    CHECK(s_port == std::vector<std::string>{"other"});
    CHECK(s_log == std::vector<std::string>{"other"});

    // The switch may turn over at any moment (JET2_AB, on the device thread): a list keeps to the way it began, and each
    // begins on the port's side too, so that no run outlives the lists drawn with the switch off.
    s_plan = JET2_PICKUP_DRAW;
    s_port.clear();
    s_on = 0;
    s_log.clear();
    jet2_pickup_begin();
    s_on = 1;
    jet2_pickup_draw(&model, &motion, 0.0f);
    CHECK(s_port == std::vector<std::string>{"begin"});
    CHECK(s_log.size() == 2);
    s_port.clear();
    jet2_pickup_begin();
    s_on = 0;
    jet2_pickup_draw(&model, &motion, 0.0f);
    CHECK(s_port == (std::vector<std::string>{"begin", "plan 2"}));

    if (s_failures) {
        printf("pickup walk: %d checks failed\n", s_failures);
        return 1;
    }
    printf("pickup walk: OK\n");
    return 0;
}
