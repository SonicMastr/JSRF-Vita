// jet2/port/game: M78. The stage's collision triangles are tested against a query by boxes kept since the stage was
// loaded. A query (CSysColiManager::RunQueries) moved every vertex of the models it touches into the world and then
// looked at each triangle by its three vertices: in 99th Street 798 vertices and 1001 triangles a tick, for 88 found,
// most of the time waiting for memory. The models never move, so the box of each triangle in the world is worked out
// once, when the stage's file is made into records (WideFiles.cpp, BuildCollisions). A query then reads 12 bytes a
// triangle, eight triangles at a time, and only the vertices of those near it are moved; a model may have none.
//
// Why no triangle the game would keep is passed over. A table holds each side of a box as a whole number of steps from
// the model's least corner, rounded outwards, and the query's box is rounded outwards the same way. The game keeps a
// triangle when the box it builds from some of the three vertices touches the query's; that box lies within the one
// over all three, which lies within the kept one. Each side goes through the same subtraction, product and conversion
// as the query's, none of which turns an order round; the two steps to spare are for the vertices, which the loader
// moves with its own sums. The triangles left take the game's path, in the game's order, so its records are the game's.
// What has no box: a triangle whose flags name a fourth vertex is near to all queries; a model with a vertex that is no
// number or that it does not have gets no table, and a query whose own box is no numbers asks none.
//
// Not the game's any more: the scratch pad after the queries, and the box of a rejected triangle that the game leaves
// in the first record past those found. Both are written before they are read.
//
// A table lies behind its stage's collision records, in their block, and the model's unused word at 0x68 says how far
// from the model; 0 is none. Whoever changes a stage's collision afterwards calls forget() (Mission/NetDoors.cpp).
//
//   JET2_TRIANGLE_BOXES=0   every triangle is looked at, as before (a switch of profile/ab_switch.h)
//   JET2_M40_CHECK=1        (collision_far.h) every triangle is looked at, and those found that a table calls far are
//                           counted as "differ"
#pragma once

#include <arm_neon.h>
#include <math.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

extern "C" int jet2_triangle_boxes_on(void);   // profile/collision_numbers.cpp

namespace jet2_boxes {

constexpr uint32_t kMost = 4096;     // triangles of a model with a table
constexpr float kSteps = 65000.0f;   // over a model's longest way along an axis

struct Eight {
    uint16_t low[3][8], high[3][8];   // x, y, z
};
struct Table {
    float origin[4], steps[4];   // a side is (place - origin) * steps
    Eight eights[1];
};

inline size_t bytes(uint32_t triangles) {
    if (triangles == 0 || triangles > kMost) return 0;
    return offsetof(Table, eights) + (triangles + 7) / 8 * sizeof(Eight);
}

// A place in whole steps: VCVT takes the fraction away and holds the number within 0 and 2^32 - 1.
inline uint32x4_t whole(float32x4_t place, const Table & table) {
    const float32x4_t steps = vmulq_f32(vsubq_f32(place, vld1q_f32(table.origin)), vld1q_f32(table.steps));
#ifdef __arm__
    // by hand: the intrinsic becomes a C++ conversion, undefined out of range, which build/x86_float_casts.py refuses
    uint32x4_t out;
    __asm__("vcvt.u32.f32 %q0, %q1" : "=w"(out) : "w"(steps));
    return out;
#else
    return vcvtq_u32_f32(steps);
#endif
}
// One step further out than it needs to be, and within 16 bits.
inline uint16x4_t low_steps(float32x4_t place, const Table & table) {
    return vqmovn_u32(vqsubq_u32(whole(place, table), vdupq_n_u32(1)));
}
inline uint16x4_t high_steps(float32x4_t place, const Table & table) {
    return vqmovn_u32(vqaddq_u32(whole(place, table), vdupq_n_u32(2)));
}

// --- when the stage is loaded ---

// Fills a model's table. False if it can have none.
template <class Model> bool fill(const Model & model, Table & table) {
    static float places[1024][4];   // the vertices in the world; an index has 10 bits
    const float * from = reinterpret_cast<const float *>(model.vertices);   // four numbers each
    const float * m = model.transform;
    const uint32_t vertices = model.vertexCnt < 1024 ? model.vertexCnt : 1024;
    float least[3], most[3];
    for (uint32_t v = 0; v < vertices; v++, from += 4) {
        for (int axis = 0; axis < 3; axis++) {
            const float place =
                (from[0] * m[axis] + m[12 + axis]) + (from[1] * m[4 + axis] + from[2] * m[8 + axis]);
            if (!(fabsf(place) < 1e30f)) return false;
            places[v][axis] = place;
            if (v == 0 || place < least[axis]) least[axis] = place;
            if (v == 0 || place > most[axis]) most[axis] = place;
        }
        places[v][3] = 0.0f;
    }
    if (vertices == 0) return false;
    for (int axis = 0; axis < 3; axis++) {
        // (by its size, for a flat floor far up: a step stays several times what a place loses by rounding)
        const float size = fmaxf(fabsf(least[axis]), fabsf(most[axis]));
        const float way = fmaxf(fmaxf(most[axis] - least[axis], size / 16.0f), 1.0f / 1024.0f);
        table.origin[axis] = least[axis];
        table.steps[axis] = kSteps / way;
    }
    table.origin[3] = table.steps[3] = 0.0f;
    for (uint32_t t = 0; t < model.triangleCnt; t++) {
        const uint32_t indices = model.triangles[t].vertexIndices, flags = model.triangles[t].flags;
        const uint32_t a = indices & 0x3FF, b = (indices >> 10) & 0x3FF, c = (indices >> 20) & 0x3FF;
        if (a >= vertices || b >= vertices || c >= vertices) return false;   // the game reads an older vertex
        uint16_t low[4] = {0, 0, 0, 0}, high[4] = {65535, 65535, 65535, 65535};
        if (((flags >> 16) & (flags >> 17) & 0x555u) == 0) {   // the six selects are 0, 1 or 2
            const float32x4_t p = vld1q_f32(places[a]), q = vld1q_f32(places[b]), r = vld1q_f32(places[c]);
            vst1_u16(low, low_steps(vminq_f32(vminq_f32(p, q), r), table));
            vst1_u16(high, high_steps(vmaxq_f32(vmaxq_f32(p, q), r), table));
        }
        Eight & eight = table.eights[t / 8];
        for (int axis = 0; axis < 3; axis++) {
            eight.low[axis][t % 8] = low[axis];
            eight.high[axis][t % 8] = high[axis];
        }
    }
    return true;
}

// Makes the model's table at `room`, where bytes(triangleCnt) are kept for it. The room of the next one.
template <class Model> unsigned char * make(Model & model, unsigned char * room) {
    model.unused_0x68 = 0;
    const size_t size = bytes(model.triangleCnt);
    if (size == 0) return room;
    memset(room, 0, size);
    if (model.vertices != NULL && model.triangles != NULL && fill(model, *reinterpret_cast<Table *>(room))) {
        model.unused_0x68 = (uint32_t)(room - reinterpret_cast<unsigned char *>(&model));
    }
    return room + size;
}

// The collision of a stage is about to be changed: its tables are not used again.
template <class Stage> void forget(Stage * stage) {
    if (stage == NULL || stage->groups == NULL) return;
    for (uint32_t g = 0; g < stage->groupCnt; g++) {
        for (uint32_t m = 0; m < stage->groups[g].modelCnt; m++) stage->groups[g].models[m].unused_0x68 = 0;
    }
}

// --- when a query is run (the game thread's, one at a time) ---

inline uint8_t marks[kMost + 8];   // of the model in hand: not 0 for a triangle near the query
inline uint16_t listed[kMost];     // the numbers of those

struct Asked {
    float32x4_t low, high;
    bool usable;   // the tables are in use and the query's box is made of numbers
};

inline Asked asked(const float * low, const float * high) {
    bool numbers = true;
    for (int axis = 0; axis < 3; axis++) numbers = numbers && low[axis] == low[axis] && high[axis] == high[axis];
    return Asked{vcombine_f32(vld1_f32(low), vld1_dup_f32(low + 2)),
                 vcombine_f32(vld1_f32(high), vld1_dup_f32(high + 2)), numbers && jet2_triangle_boxes_on() != 0};
}

// The triangles of a model to look at, and the vertices they need.
struct Near {
    const uint16_t * list;    // their numbers, rising; NULL: 0 to count - 1
    uint32_t count;
    uint32_t first, vertices;
    bool marked;              // marks holds what the table says
    bool nothing;             // none is near
    bool beyond(uint32_t t) const { return marked && marks[t] == 0; }
};

// Which of eight boxes touch the query's along one axis.
inline uint16x8_t touch(const Eight & eight, int axis, uint16x8_t low, uint16x8_t high) {
    return vandq_u16(vcleq_u16(vld1q_u16(eight.low[axis]), high), vcgeq_u16(vld1q_u16(eight.high[axis]), low));
}

// Marks the triangles whose kept box touches the query's.
inline void mark(const Table & table, uint32_t triangles, const Asked & query) {
    const uint16x4_t low = low_steps(query.low, table), high = high_steps(query.high, table);
    const uint16x8_t low_x = vdupq_lane_u16(low, 0), low_y = vdupq_lane_u16(low, 1), low_z = vdupq_lane_u16(low, 2);
    const uint16x8_t high_x = vdupq_lane_u16(high, 0), high_y = vdupq_lane_u16(high, 1);
    const uint16x8_t high_z = vdupq_lane_u16(high, 2);
    uint8_t * out = marks;
    const Eight * eight = table.eights;
    for (uint32_t n = (triangles + 7) / 8; n != 0; n--, eight++, out += 8) {
        __builtin_prefetch(reinterpret_cast<const char *>(eight) + 192);
        __builtin_prefetch(reinterpret_cast<const char *>(eight) + 224);
        __builtin_prefetch(reinterpret_cast<const char *>(eight) + 256);
        const uint16x8_t x = touch(*eight, 0, low_x, high_x), y = touch(*eight, 1, low_y, high_y);
        vst1_u8(out, vmovn_u16(vandq_u16(vandq_u16(x, y), touch(*eight, 2, low_z, high_z))));
    }
    for (uint32_t t = triangles; t % 8 != 0; t++) marks[t] = 0;   // the last eight's places without a triangle
}

// What to look at in a model for a query with this mask. `all`: every triangle, whatever the table says (a check, or
// the records are nearly full: what the game writes into the last one is then the game's too).
template <class Model> Near look(const Model & model, const Asked & query, uint32_t mask, bool all) {
    Near out = {NULL, model.triangleCnt, 0, model.vertexCnt, false, false};
    if (model.unused_0x68 == 0 || !query.usable) return out;
    const unsigned char * at = reinterpret_cast<const unsigned char *>(&model) + model.unused_0x68;
    mark(*reinterpret_cast<const Table *>(at), model.triangleCnt, query);
    out.marked = true;
    if (all) return out;
    uint32_t count = 0, first = 0x3FF, last = 0;
    for (uint32_t from = 0; from < model.triangleCnt; from += 4) {
        uint32_t four;
        memcpy(&four, marks + from, 4);
        if (four == 0) continue;
        for (uint32_t t = from; t < from + 4; t++) {
            if (marks[t] == 0 || (model.triangles[t].flags & mask & 0xFFFF) == 0) continue;
            listed[count++] = (uint16_t)t;
            const uint32_t indices = model.triangles[t].vertexIndices;
            for (int k = 0; k < 30; k += 10) {
                const uint32_t v = (indices >> k) & 0x3FF;
                if (v < first) first = v;
                if (v > last) last = v;
            }
        }
    }
    out.list = listed;
    out.count = count;
    out.nothing = count == 0;
    out.first = first;
    out.vertices = last + 1 - first;
    return out;
}

}  // namespace jet2_boxes
