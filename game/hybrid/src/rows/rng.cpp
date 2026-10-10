// game::replacements()'s rows for one area (spec M12-D9):
// the random number generator (game/src/rng.cpp, spec M7).
#include "rows/rows.h"

#include "rng.h"

namespace game::rows {

std::vector<Replacement> rng() {
    return {
#include "overrides/rng.inc"
        JSRF_REPLACE_PLANTED(0x0014C2D0, planted_rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600"),
    };
}

}  // namespace game::rows
