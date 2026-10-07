// Saving every spot's marks in the progress object (graffiti.h): 0x0003E930.
#include "game/global.h"
#include "graffiti/graffiti.h"
#include "progress/progress.h"

namespace game::graffiti {

// 0x0003E930, thiscall with no stack argument. For each spot of Registry::spots, in list order, whose stage and index
// are both not -1 (CMP ECX,-1; CMP EAX,-1), two calls of the progress object's set_stage_slot (0x0003A3A0, ECX =
// 0x001EFFB0): half 0 with marks, then half 1 with marks_2, the stage and index read again for the second call. The
// original leaves the last spot pointer (0) in ESI and EAX as the last call left it; its callers 0x0004B650 and
// 0x0005BB90 overwrite EAX before reading it.
void save_marks(Registry* self) {
    progress::Progress& saved = global<progress::Progress>(progress::kProgress);
    for (xmem::GuestAddr s = self->spots.first; s != 0; s = global<Spot>(s).next_spot) {
        const Spot& spot = global<Spot>(s);
        if (spot.stage == 0xFFFFFFFFu || spot.index_in_stage == 0xFFFFFFFFu) continue;
        progress::set_stage_slot(&saved, spot.stage, spot.index_in_stage, 0, spot.marks);
        progress::set_stage_slot(&saved, spot.stage, spot.index_in_stage, 1, spot.marks_2);
    }
}

}  // namespace game::graffiti
