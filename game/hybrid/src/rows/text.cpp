// game::replacements()'s rows for one area (spec M12-D9):
// the text printer, the checkpoints and the light (game/src/text/), and the folded setters next to them
// (game/src/common/dword_setters.cpp).
#include "rows/rows.h"

#include "common/dword_setters.h"
#include "footprints.h"
#include "footprints_support.h"
#include "footprints_text.h"
#include "text/text.h"

namespace game::rows {
namespace {

// Why A/B cannot compare kill_checkpoints_in_game: it kills the checkpoints and their whole subtree through kill_list
// (0x00011C20), which is lockstep-only for the same reason (rows/task.cpp). integration_diff's hash compare checks it.
constexpr const char* kKillsSubtree = "it kills a task's whole subtree (kill_list), which no footprint can bound";

}  // namespace

std::vector<Replacement> text() {
    return {
#include "overrides/text.inc"
    };
}

}  // namespace game::rows
