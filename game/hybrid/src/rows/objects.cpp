// game::replacements()'s rows for one area (spec M12-D9): the object classes of 0x000AD000-0x000C4000
// (game/src/objects/).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_objects.h"
#include "footprints_support.h"
#include "objects/objects.h"

namespace game::rows {
namespace {

// Why A/B cannot compare the rows that call a virtual method or a table's handler: the callee is any object's code,
// which writes memory no footprint names, and A/B would run it twice. The hash compare of integration_diff checks them.
constexpr const char* kCallsMethods = "it calls virtual methods of other objects, which write memory no footprint "
                                      "names: A/B would run them twice";
// The draws also reach the renderer.
constexpr const char* kDraws = "it calls virtual methods that draw: A/B would draw twice (spec M20-D3)";

}  // namespace

std::vector<Replacement> objects() {
    return {
#include "overrides/objects.inc"
    };
}

}  // namespace game::rows
