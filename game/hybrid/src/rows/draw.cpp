// game::replacements()'s rows for one area (spec M12-D9):
// the drawing objects of vtable 0x001CAA8C, the volume transform and the gamma ramp (game/src/draw/).
#include "rows/rows.h"

#include "draw/draw.h"
#include "footprints.h"
#include "footprints_support.h"

namespace game::rows {

std::vector<Replacement> draw() {
    return {
#include "overrides/draw.inc"
    };
}

}  // namespace game::rows
