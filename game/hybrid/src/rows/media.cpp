// game::replacements()'s rows for one area (spec M12-D9):
// the media loader's talk-event, title, logo and mark texture handlers and the zone list (game/src/media/), with the
// three functions outside S1 they call and the folded functions they need (game/src/common/read_dword_at_0.cpp and
// list_at_0c.cpp).
#include "rows/rows.h"

#include "common/list_at_0c.h"
#include "common/read_dword_at_0.h"
#include "footprints.h"
#include "media/media.h"
#include "media/nibble_decoder.h"

namespace game::rows {

std::vector<Replacement> media() {
    using footprints::nothing;
    return {
#include "overrides/media.inc"
    };
}

}  // namespace game::rows
