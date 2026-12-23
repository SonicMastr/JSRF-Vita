#include "route_steer.h"

#include <cmath>
#include <cstdlib>

namespace route {
namespace {

constexpr float PI = 3.14159265358979f;
// The game squares a turn smaller than this (CPlayerInput.cpp: `if (ABS(turn) < 0x2AAA)`, t = turn / 10922), 60 degrees.
constexpr int CURVE = 0x2AAA;          // 10922

float radians(int angle) { return angle * (PI / 32768.0f); }

}  // namespace

int angle_of(float x, float y) {
    return static_cast<int>(std::lround(std::atan2(x, y) * (32768.0f / PI)));
}

int angle_difference(int from, int to) {
    int difference = (to & 0xFFFF) - (from & 0xFFFF);
    if (difference > 0x7FFF) difference -= 0x10000;
    if (difference < -0x8000) difference += 0x10000;
    return difference;
}

int pad_angle_for(int heading, int view_yaw) {
    const int turn = angle_difference(view_yaw, heading);
    if (std::abs(turn) >= CURVE) return turn & 0xFFFF;   // outside the curve the stick is added to the view as it is
    // The game turns a pad angle `a` into turn = a * |a| / 10922; this is that solved for a.
    const int stick = static_cast<int>(std::lround(std::sqrt(std::abs(turn) * float(CURVE))));
    return (turn < 0 ? -stick : stick) & 0xFFFF;
}

void stick_at(int pad_angle, Pad & pad) {
    pad.lx = static_cast<int16_t>(std::lround(32767.0f * std::sin(radians(pad_angle))));
    pad.ly = static_cast<int16_t>(std::lround(32767.0f * std::cos(radians(pad_angle))));
}

}  // namespace route
