// game::replacements()'s rows for one area (spec M12-D9):
// the seeded random generators (game/src/random/).
#include "rows/rows.h"

#include "footprints.h"
#include "random/random.h"

namespace game::rows {

std::vector<Replacement> random() {
    return {
#include "overrides/random.inc"
    };
}

}  // namespace game::rows
