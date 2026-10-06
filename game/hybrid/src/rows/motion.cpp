// game::replacements()'s rows for one area (spec M12-D9):
// animation time (game/src/motion/).
#include "rows/rows.h"

#include "footprints.h"
#include "motion/motion.h"

namespace game::rows {

std::vector<Replacement> motion() {
    return {
        // It writes only the frame, its second stack argument.
        with_footprint(JSRF_REPLACE(0x0005E030, motion::advance_frame, "D944240C8B4C"),
                       footprints::object_at_argument<1, 4>),
    };
}

}  // namespace game::rows
