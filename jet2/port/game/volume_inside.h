// jet2/port/game: the game's volume test (someVecsDirectionCheck, 0x0004A6F0, in JSRF/Core/GameHelpers.cpp) as one
// function. The regions of the stage, the talk triggers, the computer players' paths and the collisions ask it.
//
// The game calls vDiff and vDot for each of the six planes (jet2/port/engine/MMath.cpp). On the Vita each passes its
// numbers through the core's registers, which a Cortex-A9 pays for both ways, and the difference goes through memory
// between the two: with 0.41 ms a frame at 99th Street the three functions were the costliest of the game's small
// maths (the m3316-street capture). The same sums in place keep every number in the float registers.
#pragma once

extern "C" int jet2_m44_volume_on(void);   // jet2/port/profile/m44_maths_switches.cpp

// Is ref on the positive side of every plane? volume holds six points, one on each plane, and then the six normals,
// three floats each. vDiff subtracts in floats; vDot multiplies and adds in doubles, (x + y) + z, and the float of that
// sum is compared, so a sum too small for a float is a zero and passes.
static inline bool jet2_inside_volume(const float * ref, const float * volume) {
    for (int i = 0; i < 6; i++) {
        const float * point = volume + 3 * i;
        const float * normal = volume + 18 + 3 * i;
        const float x = point[0] - ref[0];
        const float y = point[1] - ref[1];
        const float z = point[2] - ref[2];
        const double dot = ((double)x * (double)normal[0] + (double)y * (double)normal[1]) + (double)z * (double)normal[2];
        if ((float)dot < 0.0f) return false;
    }
    return true;
}
