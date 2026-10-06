// game::replacements()'s rows for one area (spec M12-D9):
// the drawing objects of vtable 0x001CAA8C and the volume transform (game/src/draw/).
#include "rows/rows.h"

#include "draw/draw.h"
#include "footprints.h"

namespace game::rows {

std::vector<Replacement> draw() {
    return {
        with_footprint(JSRF_REPLACE_FASTCALL(0x00048100, draw::construct_draw_object, "8BC133C9BA0A"),
                       footprints::object_at_ecx<sizeof(draw::DrawObject)>),
        // It writes only the volume its first stack argument names (the matrix functions it calls write only that).
        with_footprint(JSRF_REPLACE(0x0004A750, draw::transform_volume, "8B4424045355"),
                       footprints::object_at_argument<0, sizeof(draw::Volume)>),
    };
}

}  // namespace game::rows
