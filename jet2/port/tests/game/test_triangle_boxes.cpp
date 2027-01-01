// The boxes kept for a stage's collision triangles (game/triangle_boxes.h): what they say against the game's own test
// of each triangle on random models, and which models get none; and the loader of a stage's file, without and with the
// edits of game/collision_patches.py: the same records, with the boxes behind them. test_triangle_boxes.py writes the
// loader's text and the types (the .inc files).
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <memory>
#include <random>
#include <vector>

#include "triangle_boxes.h"

static bool g_on = true;
extern "C" int jet2_triangle_boxes_on(void) { return g_on; }

typedef unsigned int UINT;
typedef unsigned char BYTE;
struct D3DVECTOR {
    float x, y, z;
};
#include "collision_types.inc"

static int g_failures;
#define CHECK(condition)                                                                  \
    do {                                                                                  \
        if (!(condition) && ++g_failures < 20) printf("%s:%d: %s\n", __FILE__, __LINE__, #condition); \
    } while (0)

static std::mt19937 g_random(78);
static int pick(int from, int to) { return std::uniform_int_distribution<int>(from, to)(g_random); }
static float real(float from, float to) { return std::uniform_real_distribution<float>(from, to)(g_random); }

// The engine's sum for a vertex (engine/MatrixStack.cpp, transform_point).
static void moved(const float * m, const float * v, float * out) {
    for (int i = 0; i < 3; i++) out[i] = (v[0] * m[i] + m[12 + i]) + (v[1] * m[4 + i] + v[2] * m[8 + i]);
}

// A model in a block with room for its boxes.
struct Case {
    std::vector<float> vertices;
    std::vector<CollisionTriangle> triangles;
    std::vector<uint32_t> block;
    CollisionModel & model() { return *reinterpret_cast<CollisionModel *>(block.data()); }
    unsigned char * room() { return reinterpret_cast<unsigned char *>(&model() + 1); }
    unsigned char * make() { return jet2_boxes::make(model(), room()); }
};

static std::unique_ptr<Case> random_case(UINT vertices, UINT triangles, float far_off, bool flat) {
    std::unique_ptr<Case> c(new Case);
    for (UINT v = 0; v < 4 * vertices; v++) c->vertices.push_back(flat && v % 4 == 1 ? 3.25f : real(-50, 50));
    for (UINT t = 0; t < triangles; t++) {
        CollisionTriangle triangle = {0, 0xFFFF};
        for (int k = 0; k < 3; k++) triangle.vertexIndices |= (UINT)pick(0, vertices - 1) << (10 * k);
        for (int k = 0; k < 6; k++) triangle.flags |= (UINT)pick(0, 2) << (16 + 2 * k);
        c->triangles.push_back(triangle);
    }
    c->block.resize((sizeof(CollisionModel) + jet2_boxes::bytes(triangles)) / 4 + 1);
    CollisionModel & model = c->model();
    memset(&model, 0xEE, sizeof model);
    const float angle = flat ? 0.0f : real(0, 6.3f), s = sinf(angle), k = cosf(angle);
    const float m[16] = {k, 0, -s, 0, 0, 1, 0, 0, s, 0, k, 0, real(-far_off, far_off), real(-far_off, far_off),
                         real(-far_off, far_off), 1};
    memcpy(model.transform, m, sizeof m);
    model.vertices = reinterpret_cast<D3DVECTOR *>(c->vertices.data());
    model.vertexCnt = vertices;
    model.triangles = c->triangles.data();
    model.triangleCnt = triangles;
    return c;
}

// The game's test of a triangle: each side of its box from the vertex its flags name.
static bool game_keeps(const CollisionModel & model, UINT t, const float * low, const float * high) {
    const float * vertices = reinterpret_cast<const float *>(model.vertices);
    const UINT indices = model.triangles[t].vertexIndices, flags = model.triangles[t].flags;
    for (int side = 0; side < 6; side++) {
        float at[3];
        moved(model.transform, vertices + 4 * ((indices >> (10 * ((flags >> (16 + 2 * side)) & 3))) & 0x3FF), at);
        const int axis = side / 2;
        if (side % 2 == 0 ? at[axis] > high[axis] : at[axis] < low[axis]) return false;
    }
    return true;
}

static void boxes_pass_over_only_what_the_game_rejects() {
    long kept = 0, near = 0, all = 0;
    for (int i = 0; i < 3000; i++) {
        const bool flat = i % 4 == 0;
        const float far_off = i % 3 == 0 ? 20000.0f : 300.0f;
        std::unique_ptr<Case> c = random_case(pick(1, 200), pick(1, 90), far_off, flat);
        CHECK(c->make() == c->room() + jet2_boxes::bytes(c->model().triangleCnt));
        CHECK(c->model().unused_0x68 == sizeof(CollisionModel));
        for (int q = 0; q < 10; q++) {
            // a query's side is now and then exactly a vertex's place: touching counts
            float low[3], high[3], at[3];
            moved(c->model().transform, &c->vertices[4 * pick(0, c->model().vertexCnt - 1)], at);
            for (int axis = 0; axis < 3; axis++) {
                const float half = real(0, 30);
                low[axis] = pick(0, 2) == 0 ? at[axis] : at[axis] - half;
                high[axis] = pick(0, 2) == 0 ? at[axis] : at[axis] + half;
                if (pick(0, 9) == 0) low[axis] -= 1e9f, high[axis] += pick(0, 1) ? 1e30f : INFINITY;
            }
            const jet2_boxes::Asked asked = jet2_boxes::asked(low, high);
            const jet2_boxes::Near found = jet2_boxes::look(c->model(), asked, 0xFFFF, false);
            CHECK(found.marked && found.list != NULL && found.nothing == (found.count == 0));
            std::vector<bool> listed(c->model().triangleCnt, false);
            for (UINT k = 0; k < found.count; k++) {
                CHECK(k == 0 || found.list[k] > found.list[k - 1]);   // in the game's order
                listed[found.list[k]] = true;
                for (int corner = 0; corner < 30; corner += 10) {
                    const UINT v = (c->triangles[found.list[k]].vertexIndices >> corner) & 0x3FF;
                    CHECK(v >= found.first && v < found.first + found.vertices);
                }
            }
            CHECK(found.count == 0 || found.first + found.vertices <= c->model().vertexCnt);
            for (UINT t = 0; t < c->model().triangleCnt; t++) {
                const bool keeps = game_keeps(c->model(), t, low, high);
                CHECK(!keeps || listed[t]);
                CHECK(listed[t] != found.beyond(t));
                kept += keeps, near += listed[t], all++;
            }
        }
    }
    CHECK(kept > 50000 && near < all / 2);
    printf("triangle boxes: of %ld tests the game keeps %ld, the boxes leave %ld to look at\n", all, kept, near);
}

// A model whose least corner is a vertex of none of its triangles: a query beyond it is near to none of them. (One near
// the least corner would be: a place below it counts as on it.)
static std::unique_ptr<Case> cornered(UINT triangles) {
    std::unique_ptr<Case> c = random_case(20, triangles, 10, true);
    for (int k = 0; k < 3; k++) c->vertices[k] = -60.0f;
    for (CollisionTriangle & triangle : c->triangles)
        for (int k = 0; k < 30; k += 10)
            if (((triangle.vertexIndices >> k) & 0x3FF) == 0) triangle.vertexIndices |= 1u << k;
    return c;
}

static void who_gets_boxes() {
    const float low[3] = {-1e6f, -1e6f, -1e6f}, high[3] = {-9e5f, -9e5f, -9e5f};   // far from everything
    const jet2_boxes::Asked asked = jet2_boxes::asked(low, high);

    // flags that name a fourth vertex: looked at, whatever the query
    std::unique_ptr<Case> c = cornered(12);
    c->triangles[7].flags |= 3u << 22;
    c->make();
    jet2_boxes::Near found = jet2_boxes::look(c->model(), asked, 0xFFFF, false);
    CHECK(found.count == 1 && found.list[0] == 7 && !found.nothing);
    found = jet2_boxes::look(c->model(), asked, 0x10000, false);   // a mask it does not have
    CHECK(found.nothing && found.count == 0);

    // everything is looked at: a check, the switch, a query that is no numbers
    found = jet2_boxes::look(c->model(), asked, 0xFFFF, true);
    CHECK(found.list == NULL && found.count == 12 && found.first == 0 && found.vertices == 20 && !found.nothing);
    CHECK(found.beyond(6) && !found.beyond(7));
    g_on = false;
    found = jet2_boxes::look(c->model(), jet2_boxes::asked(low, high), 0xFFFF, false);
    CHECK(found.list == NULL && found.count == 12 && !found.marked && !found.beyond(6));
    g_on = true;
    for (int side = 0; side < 6; side++) {
        float box[6] = {-1e6f, -1e6f, -1e6f, -9e5f, -9e5f, -9e5f};
        box[side] = NAN;
        found = jet2_boxes::look(c->model(), jet2_boxes::asked(box, box + 3), 0xFFFF, false);
        CHECK(found.list == NULL && found.count == 12 && found.vertices == 20 && !found.nothing);
    }

    // a model with no numbers among its vertices, with a vertex it does not have, with too many triangles, with none
    for (float odd : {NAN, INFINITY, -INFINITY, 1e35f}) {
        c = random_case(20, 12, 10, false);
        c->vertices[4 * 13 + 1] = odd;
        CHECK(c->make() == c->room() + jet2_boxes::bytes(12) && c->model().unused_0x68 == 0);
        found = jet2_boxes::look(c->model(), asked, 0xFFFF, false);
        CHECK(found.list == NULL && found.count == 12 && found.vertices == 20);
    }
    c = random_case(20, 12, 10, false);
    c->triangles[3].vertexIndices = 20u << 10;
    c->make();
    CHECK(c->model().unused_0x68 == 0);
    c = cornered(jet2_boxes::kMost);
    c->make();
    CHECK(c->model().unused_0x68 != 0);
    found = jet2_boxes::look(c->model(), asked, 0xFFFF, false);
    CHECK(found.nothing);
    c = random_case(20, jet2_boxes::kMost + 1, 10, false);
    CHECK(c->make() == c->room() && c->model().unused_0x68 == 0);
    c = random_case(20, 12, 10, false);
    c->model().triangleCnt = 0;
    CHECK(c->make() == c->room() && c->model().unused_0x68 == 0);

    // forgotten
    c = random_case(20, 12, 10, false);
    c->make();
    CollisionModelGroup group = {};
    group.models = &c->model();
    group.modelCnt = 1;
    Collisions stage = {};
    stage.groups = &group;
    stage.groupCnt = 1;
    jet2_boxes::forget(&stage);
    CHECK(c->model().unused_0x68 == 0);
    stage.groups = NULL;
    jet2_boxes::forget(&stage);
    jet2_boxes::forget<Collisions>(NULL);
}

// --- the loader ---
template <class T> static inline void RdDisc(T * out, const BYTE * base, UINT offset) {
    memcpy(out, base + offset, sizeof(T));
}
namespace original {
#include "original_loader.inc"
}
namespace patched {
#include "patched_loader.inc"
}

static std::vector<uint32_t> g_file;
static UINT place(UINT bytes) {
    const UINT at = (UINT)g_file.size() * 4;
    g_file.resize(g_file.size() + (bytes + 3) / 4);
    return at;
}
template <class T> static T & at(UINT offset) {
    return *reinterpret_cast<T *>(reinterpret_cast<BYTE *>(g_file.data()) + offset);
}

static void the_loader_keeps_the_boxes_behind_its_records() {
    for (int i = 0; i < 200; i++) {
        g_file.clear();
        const UINT head = place(sizeof(CollisionsDisc));
        const UINT groups = pick(0, 5), sets = place(groups * sizeof(CollisionModelGroupDisc));
        at<CollisionsDisc>(head).sets = groups != 0 ? sets : 0;
        at<CollisionsDisc>(head).count = groups;
        for (UINT g = 0; g < groups; g++) {
            const UINT count = pick(0, 4), models = pick(0, 5) == 0 ? 0 : place(count * sizeof(CollisionModelDisc));
            CollisionModelGroupDisc & group = at<CollisionModelGroupDisc>(sets + g * sizeof(CollisionModelGroupDisc));
            group.models = models;
            group.modelCount = count;
            for (UINT m = 0; models != 0 && m < count; m++) {
                const UINT vertices = pick(1, 30), triangles = pick(0, 40);
                const UINT points = place(vertices * 16), faces = place(triangles * sizeof(CollisionTriangle));
                for (UINT v = 0; v < 4 * vertices; v++) at<float>(points + 4 * v) = real(-50, 50);
                for (UINT t = 0; t < triangles; t++) {
                    CollisionTriangle & face = at<CollisionTriangle>(faces + t * sizeof(CollisionTriangle));
                    for (int k = 0; k < 3; k++) face.vertexIndices |= (UINT)pick(0, vertices - 1) << (10 * k);
                    face.flags = 0x0210FFFF;
                }
                CollisionModelDisc & model = at<CollisionModelDisc>(models + m * sizeof(CollisionModelDisc));
                for (int k = 0; k < 16; k++) model.transform[k] = k % 5 == 0 ? 1.0f : k > 11 ? real(-500, 500) : 0.0f;
                model.vertices = points;
                model.vertexCount = vertices;
                model.triangles = pick(0, 9) == 0 ? 0 : faces;
                model.triangleCount = triangles;
                model.unused68 = 0xDEADBEEF;   // the word means nothing in a file
                model.unused6C = m;
            }
        }
        const BYTE * file = reinterpret_cast<const BYTE *>(g_file.data());
        BYTE * game = original::BuildCollisions(file);
        BYTE * ours = patched::BuildCollisions(file);
        const Collisions & a = *(Collisions *)game;
        const Collisions & b = *(Collisions *)ours;
        CHECK(a.groupCnt == groups && b.groupCnt == groups && (b.groups == NULL) == (a.groups == NULL));
        for (UINT g = 0; g < groups; g++) {
            CHECK(a.groups[g].modelCnt == b.groups[g].modelCnt);
            CHECK((a.groups[g].models == NULL) == (b.groups[g].models == NULL));
            for (UINT m = 0; a.groups[g].models != NULL && m < a.groups[g].modelCnt; m++) {
                CollisionModel one = a.groups[g].models[m], two = b.groups[g].models[m];
                const UINT offset = two.unused_0x68;
                CHECK((offset != 0) == (two.triangleCnt != 0 && two.triangles != NULL));
                CHECK(offset == 0 || ((size_t)&b.groups[g].models[m] + offset) % 32 == 0);
                one.unused_0x68 = two.unused_0x68 = 0;
                CHECK(memcmp(&one, &two, sizeof one) == 0);
                if (offset == 0) continue;
                float point[3];
                const CollisionModel & model = b.groups[g].models[m];
                moved(model.transform, reinterpret_cast<const float *>(model.vertices), point);
                const jet2_boxes::Near found = jet2_boxes::look(model, jet2_boxes::asked(point, point), 0xFFFF, false);
                for (UINT t = 0; t < model.triangleCnt; t++)
                    CHECK(!game_keeps(model, t, point, point) || !found.beyond(t));
            }
        }
        operator delete(game);
        operator delete(ours);
    }
}

int main() {
    boxes_pass_over_only_what_the_game_rejects();
    who_gets_boxes();
    the_loader_keeps_the_boxes_behind_its_records();
    if (g_failures) {
        printf("%d failures\n", g_failures);
        return 1;
    }
    printf("triangle boxes: all checks passed\n");
    return 0;
}
