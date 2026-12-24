// jet2/port/game: CCarGroup::FindTrackSegment's answer, remembered.
//
// PointOnTrack finds, several times a car and tick, the track segment a distance lies in, by a recursive search that
// loads a point of the table three times a level, far apart in memory. A car moves a little a tick, so the answer is
// almost always the segment found before, or one next to it, and looking there first costs two loads of one line.
//
// Why the answer is the search's own. Let the table's distances not decrease (checked when the group makes its
// curves; a table that is not like that never takes this way), and let s < last with
// (float)table[s].distance < distance < (float)table[s + 1].distance, both strict. The search over (0, last) only ever
// returns s then: a sub-search returns its first index a when table[a] <= distance < table[a + 1], which with the
// order leaves only a = s, or its last index b when distance >= table[b] and table[b] >= distance, so
// table[b] == distance, which no index has. And it does return s: a range that holds s and s + 1 either answers with
// s as its first index, or splits at mid (a < mid < b), where the half that does not hold them finds nothing (its
// entry test fails) and the one that does is such a range again. Equality is left to the search: with equal distances
// it may return another index.
#pragma once

#include <stdint.h>

struct Jet2TrackTable {
    const void * table;
    unsigned last;      // the index of the last point, as registered
    bool ordered;
};

// Direct mapped by the table's address: a stage has a few tracks. A table pushed out of its place is searched.
inline Jet2TrackTable jet2_track_tables[64];
// The segments found, by table and stretch of 16 units of distance.
inline unsigned jet2_track_hints[512];

static inline unsigned jet2_track_slot(const void * table) {
    return (reinterpret_cast<uintptr_t>(table) >> 4) & 63;
}

// The group's table of `count` points has come into use (CCarGroup::MakeTrackCurves reads the same points). A table
// loaded later at the same address is registered again by its own group.
template <class Point>
inline void jet2_track_register(const Point * table, unsigned count) {
    Jet2TrackTable & known = jet2_track_tables[jet2_track_slot(table)];
    known.table = table;
    known.last = count - 1;
    known.ordered = count >= 2;
    for (unsigned i = 1; known.ordered && i < count; i++) {
        known.ordered = table[i - 1].distance <= table[i].distance;
    }
}

// What group->FindTrackSegment(table, distance, 0, last) returns.
template <class Group, class Point>
inline int jet2_track_segment(Group * group, Point * table, float distance, unsigned last) {
    const unsigned slot = jet2_track_slot(table);
    const Jet2TrackTable & known = jet2_track_tables[slot];
    unsigned * hint = nullptr;
    if (known.table == table && known.last == last && known.ordered && distance >= 0.0f && distance < 1.0e9f) {
        hint = &jet2_track_hints[(slot * 61 + (static_cast<unsigned>(distance) >> 4)) & 511];
        const unsigned remembered = *hint;
        // the remembered segment, the next, the one before (at 0 it wraps past `last` and is passed over), the next
        // but one
        for (const unsigned segment : {remembered, remembered + 1, remembered - 1, remembered + 2}) {
            if (segment < last && static_cast<float>(table[segment].distance) < distance &&
                distance < static_cast<float>(table[segment + 1].distance)) {
                *hint = segment;
                return static_cast<int>(segment);
            }
        }
    }
    const int found = group->FindTrackSegment(table, distance, 0, last);
    if (hint != nullptr && found >= 0) {
        *hint = static_cast<unsigned>(found);
    }
    return found;
}
