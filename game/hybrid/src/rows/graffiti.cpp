// game::replacements()'s rows for one area (spec M12-D9):
// the graffiti-spot registry at 0x002314B0 and the spot task's tracking table (game/src/graffiti/).
#include "rows/rows.h"

#include "footprints.h"
#include "graffiti/graffiti.h"

namespace game::rows {

std::vector<Replacement> graffiti() {
    using graffiti::Registry;
    return {
        // The registry's methods, __thiscall; the ones with no stack argument bind as fastcall (spec M12-D4). The
        // registry is a game global, so its own writes are compared anyway; its rows still name it (spec M12-D6).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003E690, graffiti::construct_registry, "8BC1C70008A5"),
                       footprints::object_at_ecx<sizeof(Registry)>),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E6F0, graffiti::queue_query, "8B911C080000"),
                       footprints::query_queued),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003E9A0, graffiti::clear_queries, "8D8118080000"),
                       footprints::object_at_ecx<sizeof(Registry)>),
        // The scalar deleting destructor frees through the CRT (spec M11-D3).
        lockstep_only(with_footprint(JSRF_REPLACE_THISCALL(0x0003EE70, graffiti::destroy_registry,
                                                           "F644240401568BF1C70608"),
                                     footprints::bytes_at_ecx<0, 4>),
                      kKernelCalls),
        // The lookups by key. 0x0003E720, 0x0003F410, 0x0003F450, 0x0003F490 and 0x0003F3D0 (not decompiled) all
        // begin with the same inlined lookup, so their bytes run to the first jump that differs.
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E720, graffiti::find_spot,
                                             "8B5424048BC225FF0000008B44810885C0741239909C000000740C"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003E750, graffiti::first_spot, "8B8108080000"), footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003F410, graffiti::set_spot_active,
                                             "8B5424048BC225FF0000008B44810885C0741F"),
                       footprints::spot_active_by_key),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003F450, graffiti::spot_active,
                                             "8B5424048BC225FF0000008B44810885C0741239909C000000740F"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003F490, graffiti::set_spot_position,
                                             "8B5424048BC225FF0000008B44810885C0742E"),
                       footprints::spot_position_by_key),
        // The counts only read. 0x0003E830 and 0x0003E870 differ first in the field they compare (+0xEC, +0xF0).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003E760, graffiti::count_spots, "8B890808000033C085C97424"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E7A0, graffiti::count_marked_spots, "51568BB10808"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E830, graffiti::count_owned_spots,
                                             "8B890808000033C085C9742C8B542404578BB9C400000085FF751283B9BC000000"
                                             "0372093991EC"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E870, graffiti::count_team_spots,
                                             "8B890808000033C085C9742C8B542404578BB9C400000085FF751283B9BC000000"
                                             "0372093991F0"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_THISCALL(0x0003E8B0, graffiti::all_spots_marked, "8B9108080000"),
                       footprints::nothing),
        // A spot definition's relocation (cdecl) writes four dwords of the definition, +0x9C to +0xB7.
        with_footprint(JSRF_REPLACE(0x0003EE20, graffiti::relocate_definition, "8B4424048B88"),
                       footprints::bytes_at_argument<0, 0x9C, 0x1C>),
        // The spot task's tracking table (a method of the task class with vtable 0x001CA558, no stack argument).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0003EBC0, graffiti::track_current_object, "538BC18B9084"),
                       footprints::spot_task_tracked),
    };
}

}  // namespace game::rows
