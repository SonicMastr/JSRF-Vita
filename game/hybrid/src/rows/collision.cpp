// game::replacements()'s rows for one area (spec M12-D9):
// the collision world at 0x0022FCE8 (game/src/collision/).
#include "rows/rows.h"

#include "collision/collision.h"
#include "footprints_support.h"

namespace game::rows {

std::vector<Replacement> collision() {
    return {
        // add_entry's two siblings (0x000162E0, 0x00016320) differ from it only in the last link's offset, at its
        // third byte (MOV EDX,[ECX+0x20]).
        with_footprint(JSRF_REPLACE_THISCALL(0x000162A0, collision::add_entry, "8B51208B4424"),
                       footprints::collision_entry_added),
        // It frees, through the CRT's heap (spec M11-D3).
        lockstep_only(JSRF_REPLACE_STDCALL(0x00019760, collision::free_block, "8B44240450E8"), kKernelCalls),
    };
}

}  // namespace game::rows
