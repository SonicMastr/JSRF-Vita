// game::replacements()'s rows for one area (spec M12-D9):
// the models' key-frame tracks and the particle emitters (game/src/model/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_model.h"
#include "footprints_support.h"
#include "model/model.h"

namespace game::rows {
namespace {

constexpr const char* kKillsTasks = "it kills tasks, relinking the task tree and the run lists anywhere, which no footprint can bound";

}  // namespace

std::vector<Replacement> model() {
    return {
#include "overrides/model.inc"
    };
}

}  // namespace game::rows
