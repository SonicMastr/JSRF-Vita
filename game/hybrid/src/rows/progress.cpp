// game::replacements()'s rows for one area (spec M12-D9):
// the game-progress object at 0x001EFFB0 (game/src/progress/, spec M12 §3) and the folded getter among its methods
// (game/src/common/read_dword_at_0c.cpp).
#include "rows/rows.h"

#include "common/read_dword_at_0c.h"
#include "footprints.h"
#include "footprints_text.h"
#include "progress/progress.h"

namespace game::rows {
namespace {

using progress::Progress;

// Every footprint of a list, in order: for a method that writes its object and an argument's memory.
template <FootprintFunction... Functions>
void all_of(const FootprintCall& call, Footprint& out) {
    (Functions(call, out), ...);
}

// The object (spec M12-D6): it lies in the game globals, which A/B compares anyway, but the row still names it.
constexpr FootprintFunction kObject = footprints::object_at_ecx<sizeof(Progress)>;
// 0x0003A4C0's two output dwords, stack arguments 0 and 1.
constexpr FootprintFunction kTwoOptions =
    all_of<footprints::object_at_argument<0, 4>, footprints::object_at_argument<1, 4>>;
// 0x0003AB60: the object (it saves the spot-map rows into its block) and the whole save file it writes.
constexpr FootprintFunction kSaveFile =
    all_of<footprints::object_at_ecx<sizeof(Progress)>, footprints::object_at_argument<0, progress::kSaveFileBytes>>;

}  // namespace

std::vector<Replacement> progress() {
    return {
#include "overrides/progress.inc"
    };
}

}  // namespace game::rows
