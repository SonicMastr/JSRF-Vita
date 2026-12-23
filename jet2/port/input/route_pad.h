// The first pad's state as the route player makes it (jet2/port/input/route_*): the Xbox's XINPUT_GAMEPAD layout, which
// host/input.cpp calls XPad and hands to the game.
#pragma once
#include <cstdint>

namespace route {

#pragma pack(push, 1)
struct Pad {
    uint16_t buttons;    // the D-pad (1 up, 2 down, 4 left, 8 right), start 0x10, back 0x20, the sticks' clicks 0x40, 0x80
    uint8_t analog[8];   // A, B, X, Y, black, white, left trigger, right trigger: 0 or how hard
    int16_t lx, ly, rx, ry;   // the sticks, up positive
};
#pragma pack(pop)

static_assert(sizeof(Pad) == 18, "XPad of host/input.cpp");

}  // namespace route
