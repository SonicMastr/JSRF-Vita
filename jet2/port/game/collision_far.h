// jet2/port/game: M40. The walks of a collision query (CSysColiManager::RunQueries over the stage's models,
// CollectObjectTriangles over the objects') built a box for every triangle their models' boxes let through, wrote it
// into the next free result record and compared it there, a dozen VCMPE and VMRS a triangle; about 15 of 16 are
// rejected. A triangle whose three vertices lie beyond one side of the query's box is now thrown out first, by NEON,
// with one transfer to the core. The walks' text stays the game's; game/collision_patches.py puts the calls in.
//
// Why it throws out only what the game throws out. The game's box of a stage triangle takes each side from one of its
// three vertices (bits 16-27 of the triangle's flags say which, 0 to 2); the box of an object triangle is fmin and fmax
// over the three. It rejects when box.min > query.max or box.max < query.min on any axis. When all three vertices are
// above query.max on an axis, so is whichever one the game takes for box.min there, and likewise below. NEON's VMIN and
// VMAX give a NaN for a NaN and VCGT is false for it, so a NaN keeps the triangle; NEON flushes denormals to zero,
// which keeps the order, so a flushed a > flushed b proves a > b (tests/game/test_collision_far.cpp). A select of 3
// would read a fourth index: such a triangle takes the game's path.
//
// The records stay the game's, byte for byte. The game writes a rejected triangle's box into the next free record,
// where the next triangle writes over it; only the box of the last one rejected after the last one kept stays. The walk
// writes that one, once a model. This holds with a count at its most too, which writes on into the last record: a
// record's bytes are those of the last write to each.
//
//   JET2_M40_TRIANGLES   the switch (on; =0 the game's walk). Read once a RunQueries and once a CollectObjectTriangles.
//   JET2_M40_CHECK=1     the game's path runs for every triangle, and the line counts those it keeps that the filter
//                        would have thrown out: "differ", which must be 0. Read once, at the first walk.
//   JET2_M40_COUNT=1     a line a second in the log: the walks' time and what they tested. CHECK has it too.
#pragma once

#include <arm_neon.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The switch is in a port unit (profile/collision_numbers.cpp), as the other walks' switches are; so are the clock and
// the log.
extern "C" int jet2_far_triangles_on(void);
extern "C" unsigned long long jet2_far_now_us(void);
extern "C" void jet2_far_line(const char * line);

namespace jet2_far {

enum { kCount = 1, kCheck = 2 };

// What the walks did since the last line. The counts of triangles are those the query's mask lets through.
struct Numbers {
    uint32_t steps;                        // calledDuringExec's walks
    uint64_t walk_us;                      // RunQueries and QueryObjects
    uint32_t stage_full, stage_out, stage_kept;     // the game's path, thrown out by the filter, recorded
    uint32_t object_full, object_out, object_kept;
    uint32_t differ;                       // CHECK: recorded by the game, though the filter would throw it out
    uint32_t models, models_again;         // stage models transformed; of those, transformed before in this step
    uint32_t vertices, vertices_again;
    uint32_t models_empty;                 // stage models transformed of which no triangle was kept
};

inline Numbers numbers;
inline int mode = -1;                      // kCount, kCheck: read at the first walk
inline unsigned long long step_start, last_line;
inline const void * seen[256];             // this step's transformed models, to count those transformed again
inline unsigned seen_count;

inline void read_mode() {
    const char * count = getenv("JET2_M40_COUNT");
    const char * check = getenv("JET2_M40_CHECK");
    mode = (count != NULL && atoi(count) != 0 ? kCount : 0) | (check != NULL && atoi(check) != 0 ? kCount | kCheck : 0);
}

inline bool checking() { return (mode & kCheck) != 0; }

// At the start of a walk: whether the filter is on.
inline bool start() {
    if (mode < 0) read_mode();
    return jet2_far_triangles_on() != 0;
}

// The query's box, ready to compare with vertices held as x, y, z, w: the w lane never says "outside".
struct Box {
    float32x4_t lo, hi;
};

inline float32x4_t corner(const float * xyz, float w) {
    return vsetq_lane_f32(w, vcombine_f32(vld1_f32(xyz), vld1_dup_f32(xyz + 2)), 3);
}

inline Box box(const float * lo, const float * hi) {
    return Box{corner(lo, -__builtin_inff()), corner(hi, __builtin_inff())};
}

// Whether the triangle a, b, c lies wholly beyond one side of the box. False when in doubt.
__attribute__((always_inline)) inline bool outside(float32x4_t a, float32x4_t b, float32x4_t c, const Box & box) {
    const float32x4_t low = vminq_f32(vminq_f32(a, b), c);
    const float32x4_t high = vmaxq_f32(vmaxq_f32(a, b), c);
    const uint32x4_t out = vorrq_u32(vcgtq_f32(low, box.hi), vcgtq_f32(box.lo, high));
    const uint32x2_t half = vorr_u32(vget_low_u32(out), vget_high_u32(out));
    return vget_lane_u32(vpmax_u32(half, half), 0) != 0;
}

// Whether the six selects in a stage triangle's flags (bits 16-27, two a side) are all 0, 1 or 2.
inline bool selects_ok(uint32_t flags) { return ((flags >> 16) & (flags >> 17) & 0x555u) == 0; }

// A stage triangle: its vertices (x, y, z, w each, in the scratch pad) by three 10-bit indices.
__attribute__((always_inline)) inline bool stage_outside(const float * vertices, uint32_t indices, uint32_t flags,
                                                         const Box & box) {
    if (!selects_ok(flags)) return false;
    return outside(vld1q_f32(vertices + 4 * (indices & 0x3FF)), vld1q_f32(vertices + 4 * ((indices >> 10) & 0x3FF)),
                   vld1q_f32(vertices + 4 * ((indices >> 20) & 0x3FF)), box);
}

// The game's box of a stage triangle whose selects are all 0, 1 or 2, into out: min x, y, z, max x, y, z (an AABB).
inline void stage_box(float * out, const float * vertices, uint32_t indices, uint32_t flags) {
    const uint32_t index[3] = {indices & 0x3FF, (indices >> 10) & 0x3FF, (indices >> 20) & 0x3FF};
    for (int side = 0; side < 6; side++) {
        const int axis = side / 2;                           // flags: min x, max x, min y, max y, min z, max z
        const uint32_t vertex = index[(flags >> (16 + 2 * side)) & 3];
        memcpy(&out[(side % 2) * 3 + axis], &vertices[4 * vertex + axis], 4);
    }
}

// An object triangle: its vertices (x, y, z each) by their indices.
__attribute__((always_inline)) inline bool object_outside(const float * vertices, uint32_t a, uint32_t b, uint32_t c,
                                                          const Box & box) {
    const float * p = vertices + 3 * a;
    const float * q = vertices + 3 * b;
    const float * r = vertices + 3 * c;
    return outside(vcombine_f32(vld1_f32(p), vld1_dup_f32(p + 2)), vcombine_f32(vld1_f32(q), vld1_dup_f32(q + 2)),
                   vcombine_f32(vld1_f32(r), vld1_dup_f32(r + 2)), box);
}

// A stage model about to be transformed: counted when the walks count.
inline void transformed(const void * model, uint32_t vertex_count) {
    if ((mode & kCount) == 0) return;
    numbers.models++;
    numbers.vertices += vertex_count;
    for (unsigned i = 0; i < seen_count; i++) {
        if (seen[i] != model) continue;
        numbers.models_again++;
        numbers.vertices_again += vertex_count;
        return;
    }
    if (seen_count < sizeof seen / sizeof seen[0]) seen[seen_count++] = model;
}

inline void begin_step() {
    if (mode < 0) read_mode();
    if ((mode & kCount) == 0) return;
    seen_count = 0;
    step_start = jet2_far_now_us();
}

// After RunQueries and QueryObjects: the step's time, and once a second the line.
inline void end_step() {
    if ((mode & kCount) == 0) return;
    const unsigned long long now = jet2_far_now_us();
    numbers.steps++;
    numbers.walk_us += now - step_start;
    if (now - last_line < 1000000) return;
    last_line = now;
    const float steps = (float)numbers.steps;
    char line[360];
    snprintf(line, sizeof line,
             "m40: %u steps, %.0f us a step; stage %.0f full %.0f out %.1f kept, %.1f models (%.1f again, %.1f empty), "
             "%.0f vertices (%.0f again); object %.0f full %.0f out %.1f kept; %u differ",
             (unsigned)numbers.steps, numbers.walk_us / steps, numbers.stage_full / steps, numbers.stage_out / steps,
             numbers.stage_kept / steps, numbers.models / steps, numbers.models_again / steps,
             numbers.models_empty / steps, numbers.vertices / steps, numbers.vertices_again / steps,
             numbers.object_full / steps, numbers.object_out / steps, numbers.object_kept / steps,
             (unsigned)numbers.differ);
    jet2_far_line(line);
    memset(&numbers, 0, sizeof numbers);
}

}  // namespace jet2_far
