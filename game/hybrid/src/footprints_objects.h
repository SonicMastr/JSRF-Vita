#pragma once
// A/B footprints (spec M9-D7, M12-D6) of the object classes (game/src/objects/): the memory outside the game globals a
// call writes, from its registers, its stack and the guest memory before the original runs. The common shapes are the
// templates of footprints.h.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// 0x000C3BE0 (ECX: the anchor table): the count, the positions, ranges, angles and directions (+0x04..+0xB4), and the
// matrix stack's next slot and cell, which the rotations are built in.
void anchors_gathered(const FootprintCall& call, Footprint& out);
// 0x000C1F20 (stack: the angles, the direction, the limit): the three angles, and the matrix stack's next slot and cell.
void angles_turned(const FootprintCall& call, Footprint& out);
// 0x000C1300 (stack: the angles, the output): the output vector, and the matrix stack's next slot and cell.
void unit_vector_rotated(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
