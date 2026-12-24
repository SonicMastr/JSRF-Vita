// jet2/port/game/track_segment.h answers as CCarGroup::FindTrackSegment over the whole table does, on every table:
// ordered ones (with equal distances too), unordered ones, ones never registered, and a table's memory used again for
// another. The search is the game's text, written by test_track_segment.py into a folder outside the repository
// (search.inc).
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

#include "../../game/track_segment.h"

typedef unsigned int UINT;

struct CarTrackPoint {
    UINT distance;
    float position[3];
};

namespace game {
static inline int rint(float value) { return (int)__builtin_lrintf(value); }   // the game's: the current rounding

struct CCarGroup {
    int FindTrackSegment(CarTrackPoint * table, float distance, UINT first, UINT last);
};

#include "search.inc"
}  // namespace game

namespace {

// The group as jet2_track_segment calls it, counting the searches it falls back to.
struct Counting {
    game::CCarGroup group;
    unsigned long searches;
    int FindTrackSegment(CarTrackPoint * table, float distance, UINT first, UINT last) {
        searches++;
        return group.FindTrackSegment(table, distance, first, last);
    }
};

std::mt19937 g_random(20261224);
unsigned long g_compared, g_differences;
Counting g_counting;

unsigned roll(unsigned sides) { return g_random() % sides; }

void compare(std::vector<CarTrackPoint> & table, unsigned count, float distance) {
    game::CCarGroup group;
    const int expected = group.FindTrackSegment(table.data(), distance, 0, count - 1);
    const int got = jet2_track_segment(&g_counting, table.data(), distance, count - 1);
    g_compared++;
    if (expected != got) {
        if (g_differences++ < 5) printf("count %u, distance %.9g: %d, the search says %d\n", count, distance, got, expected);
    }
}

// count points, then one more that only the search's read past the end sees.
void fill(std::vector<CarTrackPoint> & table, unsigned count, bool ordered) {
    UINT at = roll(3) == 0 ? roll(50) : 0;
    for (unsigned i = 0; i <= count; i++) {
        table[i].distance = at;
        at += roll(4) == 0 ? 0 : roll(40);      // equal distances too
    }
    if (!ordered) {
        for (unsigned i = 0; i < count; i++) std::swap(table[i], table[roll(count)]);
    }
}

float some_distance(const std::vector<CarTrackPoint> & table, unsigned count) {
    const float end = (float)table[count - 1].distance;
    switch (roll(8)) {
    case 0: return (float)table[roll(count)].distance;                                      // on a point
    case 1: return std::nextafterf((float)table[roll(count)].distance, -1.0e9f);            // just before one
    case 2: return std::nextafterf((float)table[roll(count)].distance, 1.0e9f);             // just after one
    case 3: return -(float)roll(100);                                                       // before the track
    case 4: return end + (float)roll(100);                                                  // past it
    case 5: return roll(2) ? NAN : INFINITY;
    default: return end > 0 ? (float)roll((unsigned)(end * 4) + 1) * 0.25f : 0.0f;
    }
}

}  // namespace

int main() {
    // tables in one block of memory, used again and again: a table's address is reused for other points
    std::vector<CarTrackPoint> memory[4];
    for (std::vector<CarTrackPoint> & table : memory) table.assign(400 + 2, CarTrackPoint{});

    for (unsigned round = 0; round < 3000; round++) {
        std::vector<CarTrackPoint> & table = memory[roll(4)];
        const unsigned count = 2 + roll(round % 3 == 0 ? 6 : 300);
        const bool ordered = roll(6) != 0;
        fill(table, count, ordered);
        jet2_track_register(table.data(), count);
        for (unsigned i = 0; i < 40; i++) compare(table, count, some_distance(table, count));

        // cars that move along it, each asking for itself and for places ahead of itself, as PointOnTrack's do
        float cars[10];
        for (float & car : cars) car = (float)roll(table[count - 1].distance + 1);
        for (unsigned tick = 0; tick < 30; tick++) {
            for (float & car : cars) {
                car += 0.3f + (float)roll(20) * 0.25f;
                for (float ahead : {0.0f, 6.0f, 18.0f}) {
                    float distance = car + ahead;
                    const float last = (float)table[count - 1].distance - 1.0f;
                    if (distance > last) distance = last;
                    compare(table, count, distance);
                }
            }
        }
    }

    // a table that was never registered, and one asked with another count than it was registered with
    std::vector<CarTrackPoint> unknown(100 + 2);
    fill(unknown, 100, true);
    for (unsigned i = 0; i < 4000; i++) compare(unknown, 100, some_distance(unknown, 100));
    jet2_track_register(unknown.data(), 100);
    for (unsigned i = 0; i < 4000; i++) compare(unknown, 60, some_distance(unknown, 60));

    // the hints must carry the usual case: a car moving on along an ordered track
    std::vector<CarTrackPoint> table(200 + 2);
    for (unsigned i = 0; i <= 200; i++) table[i].distance = i * 25;
    jet2_track_register(table.data(), 200);
    g_counting.searches = 0;
    const unsigned long before = g_compared;
    for (float car = 1.0f; car < 4900.0f; car += 1.5f) {
        compare(table, 200, car);
        compare(table, 200, car + 30.0f);
    }
    const unsigned long asked = g_compared - before;
    printf("track segments: %lu answers compared, %lu differences; of %lu for a moving car %lu needed the search\n",
           g_compared, g_differences, asked, g_counting.searches);
    if (g_counting.searches * 5 > asked) {
        printf("the hints are not used\n");
        return 1;
    }
    return g_differences != 0;
}
