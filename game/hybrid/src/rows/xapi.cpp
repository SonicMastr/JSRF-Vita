// game::replacements()'s rows for one area (spec M12-D9):
// XAPILIB's heap and XAPI's virtual memory (game/src/xapi/, spec M11 §4).
#include "rows/rows.h"

#include "footprints.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"

namespace game::rows {

std::vector<Replacement> xapi() {
    return {
#include "overrides/xapi.inc"
    };
}

}  // namespace game::rows
