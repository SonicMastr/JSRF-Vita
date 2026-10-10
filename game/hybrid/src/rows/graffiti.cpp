// game::replacements()'s rows for one area (spec M12-D9):
// the graffiti-spot registry at 0x002314B0 and the spot task's tracking table (game/src/graffiti/).
#include "rows/rows.h"

#include "footprints.h"
#include "graffiti/graffiti.h"

namespace game::rows {

std::vector<Replacement> graffiti() {
    using graffiti::Registry;
    return {
#include "overrides/graffiti.inc"
    };
}

}  // namespace game::rows
