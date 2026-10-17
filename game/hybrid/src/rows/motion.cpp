// game::replacements()'s rows for one area (spec M12-D9):
// animation time (game/src/motion/).
#include "rows/rows.h"

#include "footprints.h"
#include "motion/motion.h"
#include "common/key_search.h"

namespace game::rows {

std::vector<Replacement> motion() {
    return {
#include "overrides/motion.inc"
    };
}

}  // namespace game::rows
