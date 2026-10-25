// game::replacements()'s rows for one area (spec M12-D9):
// the renderer library's device wrapper and render objects (game/src/render/, spec M20).
#include "rows/rows.h"

#include "footprints.h"
#include "footprints_support.h"
#include "render/render.h"

namespace game::rows {
namespace {

// Why A/B cannot compare a row that reaches the XDK or the render device's methods: the Direct3D functions and the
// render objects have an effect outside guest memory (the recorded draws, the device state) that A/B would repeat
// when it calls the original after the replacement. integration_diff's hash compare checks these rows.
constexpr const char* kXdkCalls = "it calls the XDK's Direct3D functions, which A/B would make twice (spec M20-D3)";
constexpr const char* kRendererCalls = "it calls the render device's virtual methods, which draw or set device state: "
                                       "A/B would make them twice (spec M20-D3)";

}  // namespace

std::vector<Replacement> render() {
    return {
#include "overrides/render.inc"
    };
}

}  // namespace game::rows
