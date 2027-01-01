// The collision walks with their NEON filter (game/collision_far.h) beside the game's own: random stages, objects and
// queries, the whole result arrays and the scratch pad the same byte for byte, with the filter and with it checked; the
// same records found when the stage's triangles are looked up by their kept boxes (game/triangle_boxes.h); the filter
// itself on random triangles, special values included; and counts at their most. test_collision_far.py writes the
// game's functions (the .inc files) without and with the edits of game/collision_patches.py.
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <chrono>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "collision_far.h"
#include "triangle_boxes.h"
#include "walk_ahead.h"

// --- the port's side (profile/collision_numbers.cpp) ---
static std::vector<std::string> g_lines;
extern "C" unsigned long long jet2_far_now_us(void) {
    using namespace std::chrono;
    return duration_cast<microseconds>(steady_clock::now().time_since_epoch()).count();
}
extern "C" void jet2_far_line(const char * line) { g_lines.push_back(line); }

// --- the game's types as its text needs them ---
#define __fastcall
#define __cdecl
#define __ptr32
typedef int BOOL;
typedef unsigned int UINT;
typedef unsigned char BYTE;
typedef uint32_t DWORD;
#define TRUE 1
#define FALSE 0

struct D3DVECTOR {
    float x, y, z;
};
struct D3DVECTOR4 {
    float x, y, z, w;
};
struct TrianglePlane {
    float v[12];
};
struct MGLTRANSFORMVERTICES {
    float * m_lpfDst;
    float * m_lpfSrc;
    float * m_lpfDstStrideBytes;
    float * m_lpfSrcStrideBytes;
};

struct ObjectCollisionNode;
struct ObjectGrindPathEntry;
#include "collision_types.inc"

static BOOL g_tick60 = TRUE;   // the lists are registered on the 60 Hz frames (Core/TickRate.hpp)

// --- the matrix library (the walks only need the points through the model's matrix) ---
static float g_matrixStack[8][16];
static float * g_top = g_matrixStack[0];
static void PushMatrix() {
    memcpy(g_top + 16, g_top, 64);
    g_top += 16;
}
static void PopMatrix() { g_top -= 16; }
static void LoadMatrix(float * m) { memcpy(g_top, m, 64); }
static void transform(const float * m, const float * v, float * out) {
    for (int i = 0; i < 4; i++) out[i] = (v[0] * m[i] + m[12 + i]) + (v[1] * m[4 + i] + v[2] * m[8 + i]);
}
static void TransformVertices(MGLTRANSFORMVERTICES * t, UINT n) {
    for (UINT k = 0; k < n; k++) transform(g_top, t->m_lpfSrc + 4 * k, t->m_lpfDst + 4 * k);
}

static D3DVECTOR4 g_scratchPad[0x2000];
static int g_failures;
#define CHECK(condition)                                               \
    do {                                                               \
        if (!(condition)) {                                            \
            if (++g_failures < 20) printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        }                                                              \
    } while (0)

static bool planted_outside(const float *, uint32_t, uint32_t, const jet2_far::Box &) { return true; }
static bool planted_outside(const float *, uint32_t, uint32_t, uint32_t, const jet2_far::Box &) { return true; }

// --- the game's functions, without and with the edits ---
#define GAME_SIDE(name)                                                       \
    namespace name {                                                          \
    static float fmax(float x, float y) { return !(y >= x) ? x : y; }         \
    static float fmin(float x, float y) { return y >= x ? x : y; }            \
    }
GAME_SIDE(original)
GAME_SIDE(patched)
GAME_SIDE(planted)

namespace original {
#include "test_collision_far_manager.h"
#include "original_collision.inc"
void CSysColiManager::TestQueryPairs() {}
CSysColiManager g_collisionManager;
}  // namespace original

namespace patched {
#include "test_collision_far_manager.h"
#include "patched_collision.inc"
void CSysColiManager::TestQueryPairs() {}
CSysColiManager g_collisionManager;
}  // namespace patched

namespace planted {
#include "test_collision_far_manager.h"
#include "planted_collision.inc"
void CSysColiManager::TestQueryPairs() {}
CSysColiManager g_collisionManager;
}  // namespace planted

// --- random worlds ---
static std::mt19937 g_random(40);
static int pick(int from, int to) { return std::uniform_int_distribution<int>(from, to)(g_random); }
static float real(float from, float to) { return std::uniform_real_distribution<float>(from, to)(g_random); }
static bool one_in(int n) { return pick(1, n) == 1; }

// A coordinate on a grid of fours, so that boxes often touch exactly; now and then a value compares treat oddly.
static float grid(float from, float to) { return 4.0f * pick((int)from / 4, (int)to / 4); }
static float special() {
    static const float values[] = {NAN, -NAN, 0.0f, -0.0f, 1e-40f, -1e-40f, INFINITY, -INFINITY};
    return values[pick(0, 7)];
}
static float coordinate(float from, float to, int specials) {
    if (specials != 0 && one_in(specials)) return special();
    return one_in(2) ? grid(from, to) : real(from, to);
}

static std::vector<std::unique_ptr<std::vector<unsigned char>>> g_owned;
template <class T> static T * make(size_t count) {
    g_owned.emplace_back(new std::vector<unsigned char>(count * sizeof(T) + 16, 0));
    return reinterpret_cast<T *>(g_owned.back()->data());
}

// Models with room behind them for their triangles' boxes, as the loader makes them (collision_patches.py, LOADER).
static CollisionModel * make_with_room(UINT count, UINT triangles_each, unsigned char ** room) {
    const size_t models = count * sizeof(CollisionModel);
    unsigned char * block = make<unsigned char>(models + count * jet2_boxes::bytes(triangles_each));
    *room = block + models;
    return reinterpret_cast<CollisionModel *>(block);
}

struct World {
    std::vector<CollisionsEntry> stages;
    std::vector<GrindPathEntry> rails_of_stage;
    std::vector<ObjectCollisionEntry> objects;
    std::vector<ObjectGrindPathNode> rails;
    std::vector<D3DVECTOR> places;   // where there is something to hit
    int specials = 0;                // one coordinate in this many is odd; 0 none
};

static AABB around(const D3DVECTOR & c, float half) {
    return AABB{{c.x - half, c.y - half, c.z - half}, {c.x + half, c.y + half, c.z + half}};
}
static D3DVECTOR somewhere(float spread) {
    return D3DVECTOR{grid(-spread, spread), grid(-32, 32), grid(-spread, spread)};
}

// The six selects of a triangle from its transformed vertices: the vertex with the least and the most on each axis.
static UINT true_selects(const float * transform_matrix, const float * vertices, const UINT * index) {
    float out[3][4];
    for (int k = 0; k < 3; k++) transform(transform_matrix, vertices + 4 * index[k], out[k]);
    UINT flags = 0;
    for (int side = 0; side < 6; side++) {
        const int axis = side / 2;
        int best = 0;
        for (int k = 1; k < 3; k++) {
            if (side % 2 == 0 ? out[k][axis] < out[best][axis] : out[k][axis] > out[best][axis]) best = k;
        }
        flags |= (UINT)best << (16 + 2 * side);
    }
    return flags;
}

static CollisionModel * make_models(World & world, UINT count, AABB * bounds) {
    unsigned char * room;
    CollisionModel * models = make_with_room(count, 40, &room);
    for (UINT i = 0; i < count; i++) {
        CollisionModel & model = models[i];
        const D3DVECTOR at = somewhere(400);
        world.places.push_back(at);
        float c = 1, s = 0;
        if (one_in(2)) {
            const float angle = real(0, 6.3f);
            c = cosf(angle);
            s = sinf(angle);
        }
        float transform_matrix[16] = {c, 0, -s, 0, 0, 1, 0, 0, s, 0, c, 0, at.x, at.y, at.z, 1};
        memcpy(model.transform, transform_matrix, sizeof transform_matrix);
        model.bounds = around(at, grid(24, 92));
        model.vertexCnt = pick(3, 60);
        float * vertices = make<float>(4 * model.vertexCnt);
        for (UINT v = 0; v < 4 * model.vertexCnt; v++) vertices[v] = coordinate(-64, 64, world.specials);
        model.vertices = reinterpret_cast<D3DVECTOR *>(vertices);
        model.triangleCnt = pick(0, 40);
        model.triangles = make<CollisionTriangle>(model.triangleCnt);
        const bool selects_true = !one_in(3);
        for (UINT t = 0; t < model.triangleCnt; t++) {
            UINT index[3];
            for (UINT & k : index) k = pick(0, model.vertexCnt - 1);
            model.triangles[t].vertexIndices = index[0] | (index[1] << 10) | (index[2] << 20);
            UINT flags = pick(0, 0xFFFF) | ((UINT)pick(0, 15) << 28);
            if (selects_true) {
                flags |= true_selects(transform_matrix, vertices, index);
            } else {
                for (int k = 0; k < 6; k++) flags |= (UINT)pick(0, 2) << (16 + 2 * k);
            }
            model.triangles[t].flags = flags;
        }
        room = jet2_boxes::make(model, room);
        if (i == 0 || model.bounds.min.x < bounds->min.x) bounds->min.x = model.bounds.min.x;
        if (i == 0 || model.bounds.min.y < bounds->min.y) bounds->min.y = model.bounds.min.y;
        if (i == 0 || model.bounds.min.z < bounds->min.z) bounds->min.z = model.bounds.min.z;
        if (i == 0 || model.bounds.max.x > bounds->max.x) bounds->max.x = model.bounds.max.x;
        if (i == 0 || model.bounds.max.y > bounds->max.y) bounds->max.y = model.bounds.max.y;
        if (i == 0 || model.bounds.max.z > bounds->max.z) bounds->max.z = model.bounds.max.z;
    }
    return models;
}

static ObjectCollisionModel * make_object_model(World & world, UINT vertex_count, UINT triangle_count,
                                                const D3DVECTOR & at) {
    ObjectCollisionModel * model = make<ObjectCollisionModel>(1);
    model->bounds = around(at, grid(24, 60));
    model->frame = pick(0, 1);
    model->vertexCnt = vertex_count;
    for (int f = 0; f < 2; f++) {
        model->vertices[f] = make<D3DVECTOR>(model->vertexCnt);
        for (UINT v = 0; v < model->vertexCnt; v++) {
            model->vertices[f][v] = D3DVECTOR{coordinate(at.x - 40, at.x + 40, world.specials),
                                              coordinate(at.y - 40, at.y + 40, world.specials),
                                              coordinate(at.z - 40, at.z + 40, world.specials)};
        }
    }
    model->triangleCnt = triangle_count;
    model->triangles = make<ObjectModelTriangle>(model->triangleCnt);
    for (UINT t = 0; t < model->triangleCnt; t++) {
        const UINT a = pick(0, model->vertexCnt - 1), b = pick(0, model->vertexCnt - 1),
                   c = pick(0, model->vertexCnt - 1);
        model->triangles[t] = ObjectModelTriangle{(a << 16) | b, (c << 16) | (UINT)pick(0, 0xFFFF),
                                                  (UINT)pick(0, 0xFFFFF)};
    }
    return model;
}

static ObjectModelNode * make_tree(World & world, int depth) {
    if (depth > 2 || one_in(3)) return NULL;
    ObjectModelNode * node = make<ObjectModelNode>(1);
    if (!one_in(5)) {
        const D3DVECTOR at = somewhere(400);
        world.places.push_back(at);
        node->model = make_object_model(world, pick(3, 24), pick(0, 20), at);
    }
    node->child = make_tree(world, depth + 1);
    node->next = one_in(2) ? make_tree(world, depth + 1) : NULL;
    return node;
}

static std::unique_ptr<World> make_world() {
    g_owned.clear();
    std::unique_ptr<World> world(new World);
    world->specials = one_in(3) ? pick(20, 200) : 0;
    world->stages.resize(pick(1, 3));
    for (CollisionsEntry & entry : world->stages) {
        Collisions * header = make<Collisions>(1);
        header->groupCnt = pick(0, 4);
        header->groups = make<CollisionModelGroup>(header->groupCnt);
        for (UINT g = 0; g < header->groupCnt; g++) {
            CollisionModelGroup & group = header->groups[g];
            group.modelCnt = pick(1, 6);
            group.models = make_models(*world, group.modelCnt, &group.bounds);
        }
        entry.header = header;
    }
    world->objects.resize(pick(0, 12));
    for (ObjectCollisionEntry & entry : world->objects) {
        entry.collision = NULL;
        if (one_in(8)) continue;
        ObjectCollisionNode * object = make<ObjectCollisionNode>(1);
        object->model = make_tree(*world, 0);
        object->id = pick(1, 100);
        object->objectId = one_in(3) ? -1 : pick(0, 10);
        entry.collision = object;
    }
    if (world->places.empty()) world->places.push_back(D3DVECTOR{0, 0, 0});
    return world;
}

static std::vector<CollisionQuery> make_queries(const World & world, int count) {
    std::vector<CollisionQuery> queries(count);
    for (CollisionQuery & query : queries) {
        memset(&query, 0, sizeof query);
        query.mask = (UINT)pick(0, 0xFFFF) | (one_in(2) ? 0x4000 : 0);
        query.objectId = one_in(2) ? -1 : pick(0, 10);
        D3DVECTOR at = world.places[pick(0, (int)world.places.size() - 1)];
        at.x += grid(-40, 40);
        at.z += grid(-40, 40);
        query.bounds = around(at, grid(4, 92));
        if (world.specials != 0 && one_in(20)) (&query.bounds.min.x)[pick(0, 5)] = special();
    }
    return queries;
}

// --- a step ---
static const size_t kStageBytes = 12000 * sizeof(StageCollisionQueryResult);
static const size_t kObjectBytes = 4800 * sizeof(ObjectCollisionTriangle);

template <class Manager> static void set_up(Manager & manager) {
    auto array = [](size_t bytes) {   // filled alike for every side: the whole array is compared
        static std::vector<std::unique_ptr<std::vector<unsigned char>>> kept;
        kept.emplace_back(new std::vector<unsigned char>(bytes));
        for (size_t i = 0; i < bytes; i++) (*kept.back())[i] = (unsigned char)(i * 7 + 3);
        return kept.back()->data();
    };
    manager.stageCollisionQueryResults = (StageCollisionQueryResult *)array(kStageBytes);
    manager.grindPathQueryResults = (GrindPath **)array(4800 * sizeof(GrindPath *));
    manager.objectQueryResults = array(kObjectBytes);
    manager.objectGrindPathQueryResults = array(4800 * sizeof(ObjectGrindPathEntry));
    manager.objectGrindPaths = NULL;
    manager.stageCollisionVertices = g_scratchPad;
    manager.transform.m_lpfSrcStrideBytes = (float *)0x10;
    manager.transform.m_lpfDstStrideBytes = (float *)0x10;
    manager.transform.m_lpfDst = (float *)g_scratchPad;
    manager.transform.m_lpfSrc = NULL;
}

template <class Manager> static void step(Manager & manager, World & world, std::vector<CollisionQuery> & queries) {
    manager.reset();
    for (CollisionsEntry & entry : world.stages) manager.registerStageCollisions(&entry);
    for (ObjectCollisionEntry & entry : world.objects) manager.registerObjectCollisions(&entry);
    for (CollisionQuery & query : queries) manager.addQuery(&query, query.objectId);
    memset(g_scratchPad, 0x55, sizeof g_scratchPad);
    manager.calledDuringExec();
}

template <class P> static long offset(P * pointer, const void * base) {
    return pointer == NULL ? -1 : (long)((const unsigned char *)pointer - (const unsigned char *)base);
}

static std::vector<unsigned char> g_scratch_copy(sizeof g_scratchPad);
static long g_found;

// `found`: only the stage records found are compared, not what lies past them.
template <class Manager>
static void same_as_game(Manager & manager, const std::vector<CollisionQuery> & game,
                         const std::vector<CollisionQuery> & other, bool found = false) {
    auto & o = original::g_collisionManager;
    for (size_t i = 0; i < game.size(); i++) {
        const CollisionQueryResults & x = game[i].results;
        const CollisionQueryResults & y = other[i].results;
        CHECK(x.stageResultCnt == y.stageResultCnt);
        CHECK(x.objectResultCnt == y.objectResultCnt);
        CHECK(offset(x.stageResults, o.stageCollisionQueryResults) ==
              offset(y.stageResults, manager.stageCollisionQueryResults));
        CHECK(offset(x.objectResults, o.objectQueryResults) == offset(y.objectResults, manager.objectQueryResults));
    }
    CHECK(o.stageResultCnt.n == manager.stageResultCnt.n);
    CHECK(o.objectResultCnt.n == manager.objectResultCnt.n);
    CHECK(memcmp(o.stageCollisionQueryResults, manager.stageCollisionQueryResults,
                 found ? o.stageResultCnt.n * sizeof(StageCollisionQueryResult) : kStageBytes) == 0);
    CHECK(memcmp(o.objectQueryResults, manager.objectQueryResults, kObjectBytes) == 0);
}

// A world without its kept boxes, until this goes: its triangles are looked up as in a stage that has none.
class BoxesAway {
public:
    explicit BoxesAway(World & world) {
        for (CollisionsEntry & entry : world.stages)
            for (UINT g = 0; g < entry.header->groupCnt; g++)
                for (UINT m = 0; m < entry.header->groups[g].modelCnt; m++) {
                    CollisionModel & model = entry.header->groups[g].models[m];
                    kept_.push_back({&model, model.unused_0x68});
                    model.unused_0x68 = 0;
                }
    }
    ~BoxesAway() {   // from the last, for two stages may share a model
        for (size_t k = kept_.size(); k-- != 0;) kept_[k].first->unused_0x68 = kept_[k].second;
    }

private:
    std::vector<std::pair<CollisionModel *, uint32_t>> kept_;
};

enum class Side { kOn, kCheck, kPlanted, kBoxes, kBoxesCheck };
static long g_boxed, g_with_boxes;   // triangles passed over by their boxes; those found in steps that used them

// `crowded`: the stage's records come to their most, and the last one is the game's with the boxes too.
static void run_world(World & world, std::vector<CollisionQuery> & queries, bool crowded = false) {
    std::vector<CollisionQuery> game = queries;
    step(original::g_collisionManager, world, game);
    memcpy(g_scratch_copy.data(), g_scratchPad, sizeof g_scratchPad);
    for (Side side : {Side::kOn, Side::kCheck, Side::kPlanted, Side::kBoxesCheck, Side::kBoxes}) {
        std::vector<CollisionQuery> other = queries;
        const bool boxes = side == Side::kBoxes || side == Side::kBoxesCheck;
        const std::unique_ptr<BoxesAway> away(boxes ? nullptr : new BoxesAway(world));
        jet2_far::mode = jet2_far::kCount | (side == Side::kOn || side == Side::kBoxes ? 0 : jet2_far::kCheck);
        jet2_far::numbers = jet2_far::Numbers();
        jet2_far::last_line = jet2_far_now_us();   // no line within the second: the numbers stay to be read
        if (side == Side::kPlanted) {
            step(planted::g_collisionManager, world, other);
            same_as_game(planted::g_collisionManager, game, other);
            CHECK(jet2_far::numbers.differ == jet2_far::numbers.stage_kept + jet2_far::numbers.object_kept);
        } else {
            step(patched::g_collisionManager, world, other);
            same_as_game(patched::g_collisionManager, game, other, side == Side::kBoxes && !crowded);
            CHECK(jet2_far::numbers.differ == 0);
            CHECK(side == Side::kBoxes || jet2_far::numbers.stage_boxed == 0);
        }
        if (side == Side::kBoxes) {   // last: the scratch pad and a record past those found are not the game's
            g_boxed += jet2_far::numbers.stage_boxed;
            g_with_boxes += jet2_far::numbers.stage_kept;
            memcpy(patched::g_collisionManager.stageCollisionQueryResults,
                   original::g_collisionManager.stageCollisionQueryResults, kStageBytes);
            continue;
        }
        CHECK(memcmp(g_scratch_copy.data(), g_scratchPad, sizeof g_scratchPad) == 0);
    }
    g_found += original::g_collisionManager.stageResultCnt + original::g_collisionManager.objectResultCnt;
}

// Stages and objects with many more triangles than the arrays hold, about half of them inside the queries: the counts
// reach their most, and rejected triangles come after it.
static std::unique_ptr<World> make_crowded_world() {
    g_owned.clear();
    std::unique_ptr<World> world(new World);
    world->stages.resize(1);
    Collisions * header = make<Collisions>(1);
    header->groupCnt = 1;
    header->groups = make<CollisionModelGroup>(1);
    CollisionModelGroup & group = header->groups[0];
    group.modelCnt = 16;
    unsigned char * room;
    group.models = make_with_room(group.modelCnt, 1500, &room);
    group.bounds = around(D3DVECTOR{0, 0, 0}, 100);
    for (UINT i = 0; i < group.modelCnt; i++) {
        CollisionModel & model = group.models[i];
        float identity[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
        memcpy(model.transform, identity, sizeof identity);
        model.bounds = group.bounds;
        model.vertexCnt = 1023;
        float * vertices = make<float>(4 * model.vertexCnt);
        for (UINT v = 0; v < 4 * model.vertexCnt; v++) vertices[v] = real(-100, 100);
        model.vertices = reinterpret_cast<D3DVECTOR *>(vertices);
        model.triangleCnt = 1500;
        model.triangles = make<CollisionTriangle>(model.triangleCnt);
        for (UINT t = 0; t < model.triangleCnt; t++) {
            UINT index[3];
            for (UINT & k : index) k = pick(0, model.vertexCnt - 1);
            model.triangles[t].vertexIndices = index[0] | (index[1] << 10) | (index[2] << 20);
            model.triangles[t].flags = 0xFFFF | true_selects(model.transform, vertices, index);
        }
        room = jet2_boxes::make(model, room);
    }
    world->stages[0].header = header;
    world->objects.resize(2);
    for (ObjectCollisionEntry & entry : world->objects) {
        ObjectCollisionNode * object = make<ObjectCollisionNode>(1);
        ObjectModelNode * node = make<ObjectModelNode>(1);
        node->model = make_object_model(*world, 3000, 8000, D3DVECTOR{0, 0, 0});
        node->model->bounds = around(D3DVECTOR{0, 0, 0}, 100);
        for (int f = 0; f < 2; f++)
            for (UINT v = 0; v < node->model->vertexCnt; v++)
                node->model->vertices[f][v] = D3DVECTOR{real(-100, 100), real(-100, 100), real(-100, 100)};
        for (UINT t = 0; t < node->model->triangleCnt; t++) node->model->triangles[t].vertexC |= 0xFFFF;
        object->model = node;
        object->objectId = -1;
        entry.collision = object;
    }
    world->places.push_back(D3DVECTOR{0, 0, 0});
    return world;
}

// The filter alone against the game's own test, on many triangles and boxes with odd values among them.
static void fuzz_filter() {
    long outside_stage = 0, outside_object = 0;
    for (int i = 0; i < 1000000; i++) {
        const int specials = one_in(4) ? 6 : 0;
        float vertices[3][4];
        for (auto & v : vertices)
            for (float & f : v) f = coordinate(-40, 40, specials);
        AABB query;
        for (int k = 0; k < 6; k++) (&query.min.x)[k] = coordinate(-40, 40, specials);
        const jet2_far::Box box = jet2_far::box(&query.min.x, &query.max.x);
        UINT flags = 0;
        for (int k = 0; k < 6; k++) flags |= (UINT)pick(0, 2) << (16 + 2 * k);
        const UINT indices = 0 | (1 << 10) | (2 << 20);
        if (jet2_far::stage_outside(&vertices[0][0], indices, flags, box)) {
            outside_stage++;
            AABB b;
            jet2_far::stage_box(&b.min.x, &vertices[0][0], indices, flags);
            CHECK(b.min.x > query.max.x || b.max.x < query.min.x || b.min.z > query.max.z || b.max.z < query.min.z ||
                  b.min.y > query.max.y || b.max.y < query.min.y);
        }
        D3DVECTOR three[3] = {{vertices[0][0], vertices[0][1], vertices[0][2]},
                              {vertices[1][0], vertices[1][1], vertices[1][2]},
                              {vertices[2][0], vertices[2][1], vertices[2][2]}};
        if (jet2_far::object_outside(&three[0].x, 0, 1, 2, box)) {
            outside_object++;
            AABB b;
            original::g_collisionManager.TriangleBounds(&b, &three[0], &three[1], &three[2]);
            CHECK(!original::g_collisionManager.AxisBoxesOverlap(&b, &query));
        }
    }
    CHECK(outside_stage > 100000 && outside_object > 100000);
    // a select of 3 reads a fourth index: never thrown out
    float far_off[4][4] = {{1000, 1000, 1000, 1}, {1000, 1000, 1000, 1}, {1000, 1000, 1000, 1}, {0, 0, 0, 1}};
    AABB query = around(D3DVECTOR{0, 0, 0}, 1);
    const jet2_far::Box box = jet2_far::box(&query.min.x, &query.max.x);
    CHECK(jet2_far::stage_outside(&far_off[0][0], 1 << 10 | 2 << 20, 0x0AAA0000u, box));
    for (int k = 0; k < 6; k++)
        CHECK(!jet2_far::stage_outside(&far_off[0][0], 1 << 10 | 2 << 20, 3u << (16 + 2 * k), box));
}

int main() {
    set_up(original::g_collisionManager);
    set_up(patched::g_collisionManager);
    set_up(planted::g_collisionManager);

    for (int i = 0; i < 300; i++) {
        std::unique_ptr<World> world = make_world();
        std::vector<CollisionQuery> queries = make_queries(*world, pick(0, 30));
        run_world(*world, queries);
    }
    CHECK(g_found > 20000);
    CHECK(g_boxed > 30000 && g_with_boxes > 50000);
    printf("walks: %ld triangles recorded over 300 steps; by the boxes %ld passed over, %ld recorded\n", g_found,
           g_boxed, g_with_boxes);

    for (int i = 0; i < 3; i++) {
        std::unique_ptr<World> world = make_crowded_world();
        std::vector<CollisionQuery> queries = make_queries(*world, 3);
        for (CollisionQuery & query : queries) {
            query.mask = 0xFFFF;
            query.objectId = -1;
            query.bounds = around(D3DVECTOR{0, 0, 0}, 40);
        }
        run_world(*world, queries, true);
        CHECK(original::g_collisionManager.stageResultCnt == 11999);
        CHECK(original::g_collisionManager.objectResultCnt == 4799);
    }

    // the filter throws out most of what the game rejects, and only that
    {
        std::unique_ptr<World> world = make_crowded_world();
        std::vector<CollisionQuery> queries = make_queries(*world, 1);
        queries[0].mask = 0xFFFF;
        queries[0].objectId = -1;
        queries[0].bounds = around(D3DVECTOR{60, 60, 60}, 20);
        world->stages[0].header->groups[0].modelCnt = 4;
        jet2_far::mode = jet2_far::kCount;
        jet2_far::numbers = jet2_far::Numbers();
        jet2_far::last_line = jet2_far_now_us();
        {
            const BoxesAway away(*world);
            step(patched::g_collisionManager, *world, queries);
        }
        const jet2_far::Numbers & n = jet2_far::numbers;
        CHECK(n.stage_full == n.stage_kept);      // true selects, no odd values: exactly the game's rejections
        CHECK(n.object_full == n.object_kept);
        CHECK(n.stage_out > 1000 && n.object_out > 1000 && n.stage_kept > 0 && n.object_kept > 0);
        CHECK(n.models == 4 && n.models_again == 0);
        const uint32_t kept = n.stage_kept, out = n.stage_out;

        // so do the boxes, before it: nearly nothing is left for the filter, which has the rest
        jet2_far::numbers = jet2_far::Numbers();
        step(patched::g_collisionManager, *world, queries);
        CHECK(n.stage_kept == kept && n.stage_boxed + n.stage_out == out && n.stage_out < 20);

        // a query near none of a model's triangles moves no vertex; a box that is wrong shows in a check
        for (CollisionQuery & query : queries) query.mask = 0;
        jet2_far::numbers = jet2_far::Numbers();
        step(patched::g_collisionManager, *world, queries);
        CHECK(n.models == 0 && n.vertices == 0 && n.stage_boxed == 4 * 1500);
        CollisionModel & model = world->stages[0].header->groups[0].models[0];
        jet2_boxes::Table & table =
            *reinterpret_cast<jet2_boxes::Table *>(reinterpret_cast<unsigned char *>(&model) + model.unused_0x68);
        for (UINT t = 0; t < model.triangleCnt; t++) table.eights[t / 8].low[1][t % 8] = 65535;
        queries[0].mask = 0xFFFF;
        jet2_far::mode = jet2_far::kCount | jet2_far::kCheck;
        jet2_far::numbers = jet2_far::Numbers();
        step(patched::g_collisionManager, *world, queries);
        CHECK(n.stage_kept == kept && n.differ > 0 && n.differ < kept);
        jet2_far::mode = jet2_far::kCount;
    }

    // a model transformed for two queries counts as transformed again; the line has its numbers
    {
        std::unique_ptr<World> world = make_crowded_world();
        world->objects.clear();
        world->stages[0].header->groups[0].modelCnt = 2;
        std::vector<CollisionQuery> queries = make_queries(*world, 2);
        for (CollisionQuery & query : queries) query.bounds = around(D3DVECTOR{0, 0, 0}, 40);
        const BoxesAway away(*world);
        jet2_far::numbers = jet2_far::Numbers();
        jet2_far::last_line = 0;
        g_lines.clear();
        step(patched::g_collisionManager, *world, queries);
        CHECK(g_lines.size() == 1);
        CHECK(g_lines[0].find("m40: 1 steps, ") == 0);
        CHECK(g_lines[0].find("4.0 models (2.0 again") != std::string::npos ||
              g_lines[0].find("4 models (2 again") != std::string::npos);
    }

    fuzz_filter();

    if (g_failures) {
        printf("%d failures\n", g_failures);
        return 1;
    }
    printf("collision far: all checks passed\n");
    return 0;
}
