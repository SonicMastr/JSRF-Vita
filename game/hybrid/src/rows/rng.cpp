// game::replacements()'s rows for one area (spec M12-D9):
// the random number generator (game/src/rng.cpp, spec M7).
#include "rows/rows.h"

#include "rng.h"

namespace game::rows {

std::vector<Replacement> rng() {
    return {
        // The random number generator (rng.h). The bytes are the originals' own, from the XBE: rng_seed whole, and
        // rng_next15 and rng_next_unit up to their masks, where the two (which share the LCG step) first differ.
        JSRF_REPLACE(0x0014C2A0, rng_seed, "8B442404A38CE52200C3"),
        JSRF_REPLACE(0x0014C2B0, rng_next15, "A18CE522006BC05583C07FA38CE5220025FF7F0000C3"),
        JSRF_REPLACE(0x0014C2D0, rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600"),
        JSRF_REPLACE_PLANTED(0x0014C2D0, planted_rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600"),
    };
}

}  // namespace game::rows
