// game::replacements()'s rows for one area (spec M12-D9):
// the stage (world) renderer (game/src/stage/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_stage.h"
#include "stage/id_table.h"
#include "stage/stage.h"

namespace game::rows {

std::vector<Replacement> stage() {
    return {
#include "overrides/stage.inc"
    };
}

}  // namespace game::rows
