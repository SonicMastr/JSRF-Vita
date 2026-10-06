// game::replacements()'s rows for one area (spec M12-D9):
// decimal digits for the number displays (game/src/digits/).
#include "rows/rows.h"

#include "digits/digits.h"
#include "footprints_support.h"

namespace game::rows {

std::vector<Replacement> digits() {
    return {
        with_footprint(JSRF_REPLACE(0x001087D0, digits::write_digits, "8B542404538B"), footprints::digits_written),
    };
}

}  // namespace game::rows
