// Turning a direction of the world into the left stick, the inverse of how the game reads the stick
// (src/JSRF/Input/CPlayerInput.cpp, the branch with no kept yaw).
//
// Angles are the game's: 16 bits, 0x10000 a turn. A heading of the world is xyToAngle(dx, dz) (0 is +z, 0x4000 is +x);
// the camera's viewYaw is such a heading, from the eye to what it looks at (PlayerCameraModes.cpp: viewYaw =
// xyToAngle(target.x - eye.x, target.z - eye.z)). A pad angle is xyToAngle(stick x, stick y), 0 forward, 0x4000 right
// (PadHost.cpp: lStickAngle).
#pragma once
#include "route_pad.h"

namespace route {

// xyToAngle (src/JSRF/Core/GameHelpers.cpp): the angle of (x, y), 0 for +y and 0x4000 for +x, in -0x8000..0x8000.
int angle_of(float x, float y);

// AngleDiff (GameHelpers.cpp): `to` - `from`, the short way round, in -0x8000..0x7FFF.
int angle_difference(int from, int to);

// The pad angle that makes the game turn the player to `heading` while the camera looks along `view_yaw`, in 0..0xFFFF.
int pad_angle_for(int heading, int view_yaw);

// The left stick fully deflected at `pad_angle`.
void stick_at(int pad_angle, Pad & pad);

}  // namespace route
