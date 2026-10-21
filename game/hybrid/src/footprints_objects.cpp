#include "footprints_objects.h"

#include "footprints.h"
#include "objects/objects.h"

namespace game::footprints {

void anchors_gathered(const FootprintCall& call, Footprint& out) {
    next_matrix(call, out);
    // From the count to the last direction's third float: 0xB0 bytes from +0x04.
    bytes_at_ecx<offsetof(objects::AnchorTable, count), 0xB0>(call, out);
}

void angles_turned(const FootprintCall& call, Footprint& out) {
    next_matrix(call, out);
    object_at_argument<0, 12>(call, out);
}

void unit_vector_rotated(const FootprintCall& call, Footprint& out) {
    next_matrix(call, out);
    object_at_argument<1, sizeof(Vector3)>(call, out);
}

}  // namespace game::footprints
