// jet2/port/game/cars_patches.py's END_EDITS: the furthest point of a track is its last point, whatever the curve was
// asked for before, and every other point is the one the game's own text gives. The functions are the game's text,
// written by test_track_end.py into a folder outside the repository (original.inc, patched.inc), over the curve and
// the group of test_car_contact_world.h.
#include <stdio.h>
#include <string.h>

#include <cmath>
#include <random>
#include <vector>

#include "../../game/track_segment.h"

typedef unsigned int UINT;
#define __declspec(x)

namespace original {
#include "test_car_contact_world.h"
#include "original.inc"
}  // namespace original

namespace patched {
#include "test_car_contact_world.h"
#include "patched.inc"
}  // namespace patched

namespace {

// One lane of `count` points, the last at `length` - 1, as every track of the disc; one point more lies behind them,
// which a read past the table sees.
template <class Group, class Track, class Point, class Vector, class Curve>
struct Lane {
    std::vector<Point> table;
    std::vector<Vector> keys;
    Track track;
    Curve curve;
    Group group;

    explicit Lane(const std::vector<UINT> & distances) {
        const UINT count = (UINT)distances.size();
        for (UINT i = 0; i <= count; i++) {
            const Vector place = {10.0f * i, 0.5f * i, -3.0f * i * i};
            table.push_back({i < count ? distances[i] : 7u, place});
            keys.push_back(place);
        }
        track = {count, distances.back() + 1};
        curve = {keys.data(), (int)count - 1, keys.data()};
        group.tracks[0] = &track;
        group.points[0] = table.data();
        group.curves[0] = &curve;
    }
    Vector at(float distance) {
        Vector out;
        group.PointOnTrack(0, distance, &out);
        return out;
    }
};
typedef Lane<original::CCarGroup, original::CarTrack, original::CarTrackPoint, original::D3DVECTOR, original::ICurve>
    Old;
typedef Lane<patched::CCarGroup, patched::CarTrack, patched::CarTrackPoint, patched::D3DVECTOR, patched::ICurve>
    New;

template <class A, class B>
bool same(const A & a, const B & b) { return memcmp(&a, &b, sizeof a) == 0; }

}  // namespace

int main() {
    std::mt19937 random(20270101);
    unsigned long wrong_ends = 0, slips = 0, ends = 0, others = 0, different = 0;
    for (unsigned round = 0; round < 2000; round++) {
        std::vector<UINT> distances = {0};
        const unsigned count = 2 + random() % 40;
        // the last two points of some tracks lie at one distance
        for (unsigned i = 1; i < count; i++) {
            distances.push_back(distances.back() + (i + 1 < count ? 1 : 0) + random() % 30);
        }
        if (distances.back() == 0) distances.back() = 1;
        Old before(distances);
        New after(distances);
        const float end = (float)distances.back();
        for (unsigned i = 0; i < 20; i++) {
            const float distance = end * (float)(random() % 1000) * 0.001f;
            others++;
            if (!same(before.at(distance), after.at(distance))) different++;
            for (const float furthest : {end, end + 0.25f, end + 60.0f}) {
                ends++;
                if (!same(after.at(furthest), after.keys[count - 1])) wrong_ends++;
                if (!same(before.at(furthest), before.keys[count - 1])) slips++;
            }
            before.at(distance);
            after.at(distance);
        }
    }
    printf("track ends: %lu of %lu are not the last point (the game's own text: %lu); %lu of %lu other points differ\n",
           wrong_ends, ends, slips, different, others);
    return wrong_ends != 0 || different != 0 || slips == 0;
}
