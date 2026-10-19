// game::replacements()'s rows for one area (spec M12-D9):
// the collision world at 0x0022FCE8 (game/src/collision/).
#include "rows/rows.h"

#include "collision/collision.h"
#include "footprints.h"
#include "footprints_support.h"

namespace game::rows {

std::vector<Replacement> collision() {
    return {
#include "overrides/collision.inc"
    };
}

}  // namespace game::rows
