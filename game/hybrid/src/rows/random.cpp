// game::replacements()'s rows for one area (spec M12-D9):
// the seeded random generators (game/src/random/).
#include "rows/rows.h"

#include "footprints.h"
#include "random/random.h"

namespace game::rows {

std::vector<Replacement> random() {
    return {
        with_footprint(JSRF_REPLACE_FASTCALL(0x00066950, random::next_fraction, "518B0169C08D"),
                       footprints::object_at_ecx<sizeof(random::Generator)>),
    };
}

}  // namespace game::rows
