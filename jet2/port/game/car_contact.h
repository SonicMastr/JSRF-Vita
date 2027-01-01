// jet2/port/game: whether CTrackCar::ContactSide may wait with CTrackCar::LaneSide until a contact asks for it.
//
// ContactSide works out the side of the line a car is on (LaneSide: three points of the tracks) before it looks at a
// single contact, every tick for every car, and the answer is read only for a stage contact in front of the car.
// LaneSide reads the car and the tracks and writes nothing the game reads back, except for one thing: each point
// selects a segment of its lane's curve (CCarGroup::PointOnTrack), and the curve keeps it. The next point selects its
// own segment first, so what the curve keeps is not seen, as long as that selection always happens. A linear curve
// ignores a segment at or past its last key (SetCurrentSegment: keys->last <= segment), and would then interpolate in
// the segment selected before. PointOnTrack clamps the distance to the track's length - 1, and asks for the last
// segment at the last point (END_EDITS of cars_patches.py); where the table's last point lies there or beyond, every
// point selects. A table that ends before it (none is expected) keeps the original's order.
#pragma once

#include <stdint.h>

// Both tracks of a group of cars reach the longest distance PointOnTrack asks for.
template <class Group>
inline bool jet2_lane_side_can_wait(const Group * owner) {
    for (int lane = 0; lane < 2; lane++) {
        const auto * track = owner->tracks[lane];
        if (track == nullptr || track->entryCount < 2) {
            return false;
        }
        const float furthest = static_cast<float>(track->length) - 1.0f;
        if (!(static_cast<float>(owner->points[lane][track->entryCount - 1].distance) >= furthest)) {
            return false;
        }
    }
    return true;
}
