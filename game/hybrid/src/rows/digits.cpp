// game::replacements()'s rows for one area (spec M12-D9):
// decimal digits for the number displays (game/src/digits/).
#include "rows/rows.h"

#include "digits/digits.h"
#include "footprints_support.h"

namespace game::rows {

std::vector<Replacement> digits() {
    return {
#include "overrides/digits.inc"
    };
}

}  // namespace game::rows
