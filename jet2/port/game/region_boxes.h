// jet2/port/game: M79. Which region of the stage a place is in, found by boxes kept since the stage was loaded.
//
// CStageRegions::FindRegion asks the regions in their order until one has the place: inside the region's own volume of
// six planes and inside one of its parts' (volume_inside.h). In 99th Street that is 47 of 124 regions on average, each
// read from memory for the sake of its first plane: 0.21 ms a frame (the m78a-corner capture), for the lights of the
// drawn objects, the camera and whatever moved out of its region. Here each region has a box around the places it can
// have, 12 bytes, and only the regions whose box has the place are asked, in the game's order. That is about one.
//
// Why no region the game would find is passed over. Inside means n . (p - x) >= 0 for each plane's point p and normal
// n. When l1, l2, l3 >= 0 make l1 n1 + l2 n2 + l3 n3 an axis, no such x lies further along that axis than
// l1 n1.p1 + l2 n2.p2 + l3 n3.p3; so each three planes that make one give a limit, and the nearest is the box's side.
// The game rounds p - x to floats, which lets in a place beyond a plane by up to |n| |p - x| / 2^24; the side is moved
// out by eight times what that comes to for a place within kFar. Further off, or for no number, all regions are asked.
// A side without a limit, or a volume with a number that is none, leaves the box open there.
//
// Most questions are asked again every tick, and twice: for an object at rest, its region and then the region's light.
// So the last answers are remembered by the place, bit for bit, and the region the search was to begin with.
//
// The regions never change after the load. setFirstMember makes the boxes of the stage it is given and forgets the
// answers of the one before; a question about other regions than those is answered without both.
//
//   JET2_REGION_BOXES=0   every region is asked, as before (a switch of profile/ab_switch.h)
#pragma once

#include <math.h>
#include <stdint.h>
#include <string.h>

#include <initializer_list>

#include "box_eights.h"

extern "C" int jet2_region_boxes_on(void);   // profile/region_switch.cpp

namespace jet2_regions {

constexpr uint32_t kMost = 256;     // the game has a bit for each in CStageRegions::visible
constexpr float kFar = 65536.0f;    // no stage reaches as far

struct Kept {
    const void * of;     // the regions these are of, or NULL
    uint32_t count;
    uint32_t listed;     // the lengths of their lists of visible regions, added up
    float origin[4], steps[4];
    jet2_boxes::Eight eights[kMost / 8];
};
inline Kept kept;   // the game thread's

struct Answer {
    uint32_t place[3];
    uint16_t hint, region;   // one more than the number: 0 is none
};
constexpr uint32_t kAnswers = 256;       // found by the topmost 8 bits of a mixture of the question
alignas(16) inline Answer answers[kAnswers];
constexpr uint16_t kNoAnswer = 65535;    // as a hint

// --- when the stage is loaded ---

struct Sides {
    double low[3], high[3];
};

// Narrows the sides by three planes: limits[] are their n . p, slacks[] how far rounding lets a place go beyond.
inline void narrow(const double (*n)[3], const double * limits, const double * slacks, const int (&planes)[3],
                   Sides & out) {
    double cross[3][3], sizes = 1.0, volume = 0.0;
    for (int k = 0; k < 3; k++) {
        const double * u = n[planes[(k + 1) % 3]], * v = n[planes[(k + 2) % 3]], * own = n[planes[k]];
        for (int i = 0; i < 3; i++) cross[k][i] = u[(i + 1) % 3] * v[(i + 2) % 3] - u[(i + 2) % 3] * v[(i + 1) % 3];
        sizes *= sqrt(own[0] * own[0] + own[1] * own[1] + own[2] * own[2]);
    }
    for (int i = 0; i < 3; i++) volume += n[planes[0]][i] * cross[0][i];
    if (!(fabs(volume) > 1e-6 * sizes)) return;   // (nearly) in one plane: they make no axis
    for (int axis = 0; axis < 3; axis++) {
        double limit = 0.0, slack = 0.0;
        bool up = true, down = true;
        for (int k = 0; k < 3; k++) {
            const double share = cross[k][axis] / volume;
            up = up && share > -1e-12;
            down = down && share < 1e-12;
            limit += share * limits[planes[k]];
            slack += fabs(share) * slacks[planes[k]];
        }
        if (up && limit + slack < out.high[axis]) out.high[axis] = limit + slack;
        if (down && limit - slack > out.low[axis]) out.low[axis] = limit - slack;
    }
}

// The sides of a volume: six points, then the six planes' normals.
inline Sides sides_of(const float * volume) {
    Sides out = {{-INFINITY, -INFINITY, -INFINITY}, {INFINITY, INFINITY, INFINITY}};
    double n[6][3], limits[6], slacks[6];
    for (int plane = 0; plane < 6; plane++) {
        double length = 0.0, off = 3.0 * kFar;
        limits[plane] = 0.0;
        for (int i = 0; i < 3; i++) {
            const double p = volume[3 * plane + i];
            n[plane][i] = volume[18 + 3 * plane + i];
            if (!(fabs(p) < 1e15 && fabs(n[plane][i]) < 1e15)) return out;
            limits[plane] += n[plane][i] * p;
            length += fabs(n[plane][i]);
            off += fabs(p);
        }
        slacks[plane] = length * off / (1 << 21);
    }
    for (int a = 0; a < 6; a++)
        for (int b = a + 1; b < 6; b++)
            for (int c = b + 1; c < 6; c++) narrow(n, limits, slacks, {a, b, c}, out);
    return out;
}

// The sides of the places a region can have: within its volume and the box around its parts. None, without a part.
template <class Part, class Region> Sides sides_of_region(const Region & region) {
    Sides own = sides_of(&region.bounds[0].x);
    Sides parts = {{INFINITY, INFINITY, INFINITY}, {-INFINITY, -INFINITY, -INFINITY}};
    for (uint32_t k = 0; k < region.subCount; k++) {
        const Sides part = sides_of(&static_cast<const Part *>(region.subs.p)[k].bounds[0].x);
        for (int axis = 0; axis < 3; axis++) {
            if (part.low[axis] < parts.low[axis]) parts.low[axis] = part.low[axis];
            if (part.high[axis] > parts.high[axis]) parts.high[axis] = part.high[axis];
        }
    }
    for (int axis = 0; axis < 3; axis++) {
        if (parts.low[axis] > own.low[axis]) own.low[axis] = parts.low[axis];
        if (parts.high[axis] < own.high[axis]) own.high[axis] = parts.high[axis];
    }
    return own;
}

// Makes the boxes of a stage's regions. NULL, or more regions than the game has bits for: none.
template <class Region, class Part, class Visuals> void make(const Visuals * visuals) {
    static Sides sides[kMost];
    kept.of = NULL;
    for (Answer & answer : answers) answer.hint = kNoAnswer;
    if (visuals == NULL || visuals->count > kMost) return;
    const Region * regions = static_cast<const Region *>(visuals->regions.p);
    double least[3] = {INFINITY, INFINITY, INFINITY}, most[3] = {-INFINITY, -INFINITY, -INFINITY};
    kept.count = visuals->count;
    kept.listed = 0;
    for (uint32_t r = 0; r < kept.count; r++) {
        kept.listed += regions[r].visibleCount;
        sides[r] = sides_of_region<Part>(regions[r]);
        for (int axis = 0; axis < 3; axis++) {
            for (double side : {sides[r].low[axis], sides[r].high[axis]}) {
                if (!(fabs(side) < kFar)) continue;
                if (side < least[axis]) least[axis] = side;
                if (side > most[axis]) most[axis] = side;
            }
        }
    }
    kept.origin[3] = kept.steps[3] = 0.0f;
    for (int axis = 0; axis < 3; axis++) {
        const bool some = least[axis] <= most[axis];
        kept.origin[axis] = some ? (float)least[axis] : 0.0f;
        kept.steps[axis] = jet2_boxes::kSteps / (some ? fmaxf((float)(most[axis] - least[axis]), 1.0f) : 1.0f);
    }
    memset(kept.eights, 0, sizeof kept.eights);
    for (uint32_t r = 0; r < kept.count; r++) {
        float low[4] = {0, 0, 0, 0}, high[4] = {0, 0, 0, 0};
        bool none = false;
        for (int axis = 0; axis < 3; axis++) {
            low[axis] = (float)fmin(fmax(sides[r].low[axis], -2.0 * kFar), 2.0 * kFar);
            high[axis] = (float)fmin(fmax(sides[r].high[axis], -2.0 * kFar), 2.0 * kFar);
            none = none || sides[r].low[axis] > sides[r].high[axis];
        }
        uint16_t from[4] = {65535, 65535, 65535, 65535}, to[4] = {0, 0, 0, 0};   // has no place
        if (!none) {
            vst1_u16(from, jet2_boxes::low_steps(vld1q_f32(low), kept.origin, kept.steps));
            vst1_u16(to, jet2_boxes::high_steps(vld1q_f32(high), kept.origin, kept.steps));
        }
        jet2_boxes::put(kept.eights[r / 8], r % 8, from, to);
    }
    kept.of = visuals;
}

// The lengths of the regions' lists of visible regions, added up.
template <class Region, class Visuals> uint32_t listed(const Visuals * visuals) {
    if (kept.of == visuals) return kept.listed;
    const Region * regions = static_cast<const Region *>(visuals->regions.p);
    uint32_t sum = 0;
    for (uint32_t r = 0; r < visuals->count; r++) sum += regions[r].visibleCount;
    return sum;
}

// --- when a place is asked for ---

// The region of a place: the answer to the same question before, or what `search` finds.
template <class Search> int answered(const void * visuals, const float * place, int hint, Search search) {
    if (kept.of != visuals || visuals == NULL || hint < -1 || hint >= (int)kMost || jet2_region_boxes_on() == 0)
        return search();
    uint32_t bits[3];
    memcpy(bits, place, sizeof bits);
    const uint16_t asked = (uint16_t)(hint + 1);
    const uint32_t mixed = bits[0] * 0x9E3779B1u + bits[1] * 0xC2B2AE3Du + bits[2] * 0x85EBCA77u + asked * 0x27D4EB2Fu;
    Answer & answer = answers[mixed >> 24];
    if (answer.hint != asked || memcmp(answer.place, bits, sizeof bits) != 0) {
        answer.region = (uint16_t)(search() + 1);
        answer.hint = asked;
        memcpy(answer.place, bits, sizeof bits);
    }
    return answer.region - 1;
}

// The regions that can have a place: from(i) is the first of them not before i, or a number past the last.
class Near {
public:
    Near(const void * visuals, const float * place) : usable_(kept.of == visuals && near_enough(place)) {
        if (!usable_ || jet2_region_boxes_on() == 0) {
            usable_ = false;
            return;
        }
        const float32x4_t at = vcombine_f32(vld1_f32(place), vld1_dup_f32(place + 2));
        const uint16x4_t steps = vqmovn_u32(jet2_boxes::whole(at, kept.origin, kept.steps));
        x_ = vdupq_lane_u16(steps, 0);
        y_ = vdupq_lane_u16(steps, 1);
        z_ = vdupq_lane_u16(steps, 2);
    }

    uint32_t from(uint32_t region) {
        if (!usable_) return region;
        while (region < kept.count) {
            if (region / 8 != eight_) look_at(region / 8);
            const uint32_t rest = near_ >> (region % 8);
            if (rest != 0) return region + (uint32_t)__builtin_ctz(rest);
            region = (region / 8 + 1) * 8;
        }
        return region;
    }

private:
    static bool near_enough(const float * place) {
        return fabsf(place[0]) <= kFar && fabsf(place[1]) <= kFar && fabsf(place[2]) <= kFar;   // false for a NaN
    }

    void look_at(uint32_t eight) {
        static const uint8_t kBits[8] = {1, 2, 4, 8, 16, 32, 64, 128};
        const jet2_boxes::Eight & boxes = kept.eights[eight];
        for (int line = 192; line < 288; line += 32) __builtin_prefetch(reinterpret_cast<const char *>(&boxes) + line);
        const uint16x8_t x = jet2_boxes::touch(boxes, 0, x_, x_), y = jet2_boxes::touch(boxes, 1, y_, y_);
        const uint16x8_t both = vandq_u16(vandq_u16(x, y), jet2_boxes::touch(boxes, 2, z_, z_));
        uint8x8_t bits = vand_u8(vmovn_u16(both), vld1_u8(kBits));
        for (int halves = 0; halves < 3; halves++) bits = vpadd_u8(bits, bits);
        near_ = vget_lane_u8(bits, 0);
        eight_ = eight;
    }

    bool usable_;
    uint16x8_t x_, y_, z_;
    uint32_t eight_ = ~0u, near_ = 0;
};

}  // namespace jet2_regions
