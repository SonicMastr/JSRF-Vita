// game::replacements()'s rows for one area (spec M12-D9):
// the task table (game/src/task/).
#include "rows/rows.h"

#include "footprints.h"
#include "task/task.h"

namespace game::rows {

std::vector<Replacement> task() {
    return {
        // The lookup by id (thiscall). It only reads. Its first six bytes are the CRT's heap_alloc's too
        // (rows/crt.cpp), which the seventh tells apart (JL here, JNE there).
        with_footprint(JSRF_REPLACE_THISCALL(0x000128C0, task::find, "8B44240485C07C"), footprints::nothing),
    };
}

}  // namespace game::rows
