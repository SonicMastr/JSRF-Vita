// game::replacements()'s rows for one area (spec M12-D9):
// the CRT's heap front end (game/src/crt/, spec M11 §4).
#include "rows/rows.h"

#include "crt/atol.h"
#include "crt/malloc.h"

namespace game::rows {

std::vector<Replacement> crt() {
    return {
#include "overrides/crt.inc"
    };
}

}  // namespace game::rows
