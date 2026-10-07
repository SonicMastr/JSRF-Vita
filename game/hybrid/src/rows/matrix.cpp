// game::replacements()'s rows for one area (spec M12-D9):
// MMATRIX, the matrix stack (game/src/matrix/, spec M9 §4, M10 §4, M11 §4).
#include "rows/rows.h"

#include "footprints.h"
#include "matrix/matrix.h"

namespace game::rows {

std::vector<Replacement> matrix() {
    return {
#include "overrides/matrix.inc"
    };
}

}  // namespace game::rows
