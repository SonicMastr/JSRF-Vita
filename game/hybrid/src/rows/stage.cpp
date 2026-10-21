// game::replacements()'s rows for one area (spec M12-D9):
// the stage (world) renderer (game/src/stage/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_stage.h"
#include "stage/anim_host.h"
#include "stage/device_slots.h"
#include "stage/ground.h"
#include "stage/handle_table.h"
#include "stage/id_table.h"
#include "stage/keyframes.h"
#include "stage/mesh_draw.h"
#include "stage/registry.h"
#include "stage/scene.h"
#include "stage/stage.h"

namespace game::rows {

std::vector<Replacement> stage() {
    return {
#include "overrides/stage.inc"
    };
}

}  // namespace game::rows
