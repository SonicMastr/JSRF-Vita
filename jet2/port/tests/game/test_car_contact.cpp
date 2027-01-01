// jet2/port/game/cars_patches.py's CONTACT_EDITS: CTrackCar::ContactSide answers the same, and every point of a track
// asked for afterwards is the same, when the side of the line and the two directions wait for a contact that asks.
// The functions are the game's text, written by test_car_contact.py into a folder outside the repository
// (original.inc: without the edits; patched.inc: with them), and run over test_car_contact_world.h.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <cmath>
#include <random>
#include <vector>

#include "../../game/car_contact.h"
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

std::mt19937 g_random(20261224);
unsigned roll(unsigned sides) { return g_random() % sides; }
float some(float from, float to) { return from + (to - from) * (float)roll(100001) * 0.00001f; }

constexpr unsigned kRoom = 4;   // points before and after a table, which a wrong segment reads

// The same tracks on both sides: a table, its curve's keys and its header.
struct Tracks {
    std::vector<uint32_t> distances[2];
    std::vector<float> places[2];
    unsigned count[2];
    unsigned length[2];
};

template <class World, class Track, class Point, class Vector>
struct Side {
    std::vector<Point> table[2];
    std::vector<Vector> keys[2];
    Track header[2];
    typename World::Curve curve[2];
};

struct WorldOriginal {
    typedef original::ICurve Curve;
};
struct WorldPatched {
    typedef patched::ICurve Curve;
};

template <class SideOf, class Group>
void lay(SideOf & side, Group & group, const Tracks & tracks) {
    for (int lane = 0; lane < 2; lane++) {
        const unsigned total = tracks.count[lane] + 2 * kRoom;
        side.table[lane].assign(total, {});
        side.keys[lane].assign(total, {});
        for (unsigned i = 0; i < total; i++) {
            side.table[lane][i].distance = tracks.distances[lane][i];
            side.table[lane][i].position = {tracks.places[lane][3 * i], tracks.places[lane][3 * i + 1],
                                            tracks.places[lane][3 * i + 2]};
            side.keys[lane][i] = {tracks.places[lane][3 * i], tracks.places[lane][3 * i + 1],
                                  tracks.places[lane][3 * i + 2]};
        }
        side.header[lane] = {tracks.count[lane], tracks.length[lane]};
        side.curve[lane] = {side.keys[lane].data() + kRoom, (int)tracks.count[lane] - 1, side.keys[lane].data() + kRoom};
        group.tracks[lane] = &side.header[lane];
        group.points[lane] = side.table[lane].data() + kRoom;
        group.curves[lane] = &side.curve[lane];
    }
}

void make(Tracks & tracks) {
    for (int lane = 0; lane < 2; lane++) {
        const unsigned count = 2 + roll(30);
        const unsigned total = count + 2 * kRoom;
        tracks.count[lane] = count;
        tracks.distances[lane].assign(total, 0);
        tracks.places[lane].assign(3 * total, 0.0f);
        uint32_t at = 100;
        for (unsigned i = 0; i < total; i++) {
            at += 1 + roll(20);
            tracks.distances[lane][i] = i == kRoom ? 0 : at;
            if (i == kRoom) at = 0;
            for (int k = 0; k < 3; k++) tracks.places[lane][3 * i + k] = some(-50.0f, 50.0f);
        }
        const unsigned end = tracks.distances[lane][kRoom + count - 1];
        // the disc's tracks end at their length less one; sometimes the length is greater, which must show
        tracks.length[lane] = roll(16) == 0 ? end + 2 + roll(30) : end + roll(2);
    }
}

uint32_t bits(float value) {
    uint32_t out;
    memcpy(&out, &value, sizeof out);
    return out;
}

unsigned long g_calls, g_points_compared, g_differences, g_kept_order;

void differ(const char * what) {
    if (g_differences++ < 5) printf("%s differs\n", what);
}

}  // namespace

int main() {
    static Side<WorldOriginal, original::CarTrack, original::CarTrackPoint, original::D3DVECTOR> old_side;
    static Side<WorldPatched, patched::CarTrack, patched::CarTrackPoint, patched::D3DVECTOR> new_side;
    for (unsigned round = 0; round < 4000; round++) {
        Tracks tracks;
        make(tracks);
        original::CCarGroup old_group;
        patched::CCarGroup new_group;
        lay(old_side, old_group, tracks);
        lay(new_side, new_group, tracks);
        if (!jet2_lane_side_can_wait(&new_group)) g_kept_order++;

        // several cars of one group in turn, as the update walks them: their points share the two curves
        for (unsigned car = 0; car < 12; car++) {
            original::CTrackCar a;
            patched::CTrackCar b;
            a.parent = &old_group;
            b.parent = &new_group;
            a.spec.flags = b.spec.flags = roll(8) == 0 ? 0x80000000u : 0u;
            a.lane = b.lane = (int)roll(2);
            const float end = (float)tracks.distances[a.lane][kRoom + tracks.count[a.lane] - 1];
            a.distance = b.distance = roll(6) == 0 ? end : some(-5.0f, end + 20.0f);
            a.lookAhead = b.lookAhead = some(0.0f, 30.0f);
            a.angles[1] = b.angles[1] = (int)roll(0x10000);
            const float vx = some(-3.0f, 3.0f), vz = some(-3.0f, 3.0f);
            a.velocity = {vx, 0.0f, vz};
            b.velocity = {vx, 0.0f, vz};

            std::vector<original::ColliderResult> old_results(roll(3) == 0 ? roll(5) : 0);
            std::vector<patched::ColliderResult> new_results(old_results.size());
            for (size_t i = 0; i < old_results.size(); i++) {
                const int type = (int)roll(4);
                const float nx = some(-1.0f, 1.0f), nz = some(-1.0f, 1.0f);
                old_results[i] = {type, {nx, 0.0f, nz}, i + 1 < old_results.size() ? &old_results[i + 1] : nullptr};
                new_results[i] = {type, {nx, 0.0f, nz}, i + 1 < new_results.size() ? &new_results[i + 1] : nullptr};
            }
            original::ColliderResult * old_first = old_results.empty() ? nullptr : &old_results[0];
            patched::ColliderResult * new_first = new_results.empty() ? nullptr : &new_results[0];
            const UINT expected = a.ContactSide(&old_first);
            const UINT got = b.ContactSide(&new_first);
            g_calls++;
            if (expected != got) differ("the contact's side");
            if (original::g_depth != 0 || patched::g_depth != 0) differ("the matrix stack's depth");

            // what comes next on the curves: points asked for by the next car, or by the next tick
            for (unsigned k = 0; k < 3; k++) {
                const int lane = (int)roll(2);
                const float top = (float)tracks.distances[lane][kRoom + tracks.count[lane] - 1];
                const float distance = roll(3) == 0 ? top + (float)roll(3) : some(-5.0f, top + 40.0f);
                original::D3DVECTOR p;
                patched::D3DVECTOR q;
                old_group.PointOnTrack(lane, distance, &p);
                new_group.PointOnTrack(lane, distance, &q);
                g_points_compared++;
                if (bits(p.x) != bits(q.x) || bits(p.y) != bits(q.y) || bits(p.z) != bits(q.z)) differ("a later point");
            }
        }
    }
    printf("car contacts: %lu calls and %lu later points compared, %lu differences; LaneSide %lu times, the original "
           "%lu; %lu groups keep the order\n",
           g_calls, g_points_compared, g_differences, patched::g_sides, original::g_sides, g_kept_order);
    if (patched::g_sides * 3 > original::g_sides) {
        printf("LaneSide does not wait\n");
        return 1;
    }
    return g_differences != 0;
}
