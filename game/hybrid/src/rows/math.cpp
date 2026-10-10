// game::replacements()'s rows for one area (spec M12-D9):
// the math library (game/src/math/, spec M10 §4) and its angle table (spec M11 §4).
#include "rows/rows.h"

#include "footprints.h"
#include "math/math.h"

namespace game::rows {

std::vector<Replacement> math() {
    return {
#include "overrides/math.inc"
    };
}

}  // namespace game::rows
