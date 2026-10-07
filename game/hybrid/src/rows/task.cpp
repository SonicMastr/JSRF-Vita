// game::replacements()'s rows for one area (spec M12-D9):
// the task system, the root class and the task manager (game/src/task/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_support.h"
#include "task/task.h"

namespace game::rows {
namespace {

// Why A/B cannot compare kill_list: it marks and unlinks every task of a subtree, which no footprint of at most
// Footprint::kMaxRegions regions can bound. integration_diff's hash compare checks it.
constexpr const char* kTaskSubtree = "it kills a whole subtree of tasks, which no footprint can bound";

}  // namespace

std::vector<Replacement> task() {
    return {
#include "overrides/task.inc"
    };
}

}  // namespace game::rows
