// The graffiti area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/graffiti.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The registry's methods, __thiscall; the ones with no stack argument bind as fastcall (spec M12-D4). The
// registry is a game global, so its own writes are compared anyway; its rows still name it (spec M12-D6).
JSRF_ROW(FASTCALL, 0x0003E690, graffiti::construct_registry,
         "8BC1C70008A5",
         footprints::object_at_ecx<sizeof(Registry)>, nullptr)
JSRF_ROW(THISCALL, 0x0003E6F0, graffiti::queue_query, "8B911C080000", footprints::query_queued, nullptr)
JSRF_ROW(FASTCALL, 0x0003E9A0, graffiti::clear_queries,
         "8D8118080000",
         footprints::object_at_ecx<sizeof(Registry)>, nullptr)
// The scalar deleting destructor frees through the CRT (spec M11-D3).
JSRF_ROW(THISCALL, 0x0003EE70, graffiti::destroy_registry,
         "F644240401568BF1C70608",
         (footprints::bytes_at_ecx<0, 4>), kKernelCalls)
// The lookups by key. 0x0003E720, 0x0003F410, 0x0003F450, 0x0003F490 and 0x0003F3D0 (not decompiled) all
// begin with the same inlined lookup, so their bytes run to the first jump that differs.
JSRF_ROW(THISCALL, 0x0003E720, graffiti::find_spot,
         "8B5424048BC225FF0000008B44810885C0741239909C000000740C",
         footprints::nothing, nullptr)
JSRF_ROW(FASTCALL, 0x0003E750, graffiti::first_spot, "8B8108080000", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003F410, graffiti::set_spot_active,
         "8B5424048BC225FF0000008B44810885C0741F",
         footprints::spot_active_by_key, nullptr)
JSRF_ROW(THISCALL, 0x0003F450, graffiti::spot_active,
         "8B5424048BC225FF0000008B44810885C0741239909C000000740F",
         footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003F490, graffiti::set_spot_position,
         "8B5424048BC225FF0000008B44810885C0742E",
         footprints::spot_position_by_key, nullptr)
// The counts only read. 0x0003E830 and 0x0003E870 differ first in the field they compare (+0xEC, +0xF0).
JSRF_ROW(FASTCALL, 0x0003E760, graffiti::count_spots, "8B890808000033C085C97424", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003E7A0, graffiti::count_marked_spots, "51568BB10808", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003E830, graffiti::count_owned_spots,
         "8B890808000033C085C9742C8B542404578BB9C400000085FF751283B9BC000000" "0372093991EC",
         footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003E870, graffiti::count_team_spots,
         "8B890808000033C085C9742C8B542404578BB9C400000085FF751283B9BC000000" "0372093991F0",
         footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0003E8B0, graffiti::all_spots_marked, "8B9108080000", footprints::nothing, nullptr)
// A spot definition's relocation (cdecl) writes four dwords of the definition, +0x9C to +0xB7.
JSRF_ROW(CDECL, 0x0003EE20, graffiti::relocate_definition,
         "8B4424048B88",
         (footprints::bytes_at_argument<0, 0x9C, 0x1C>), nullptr)
// The spot task's tracking table (a method of the task class with vtable 0x001CA558, no stack argument).
JSRF_ROW(FASTCALL, 0x0003EBC0, graffiti::track_current_object, "538BC18B9084", footprints::spot_task_tracked, nullptr)
// --- Round 2 ---
// Saving the marks writes only the progress object (0x001EFFB0), a game global.
JSRF_ROW(FASTCALL, 0x0003E930, graffiti::save_marks, "568BB1080800", footprints::nothing, nullptr)
JSRF_ROW(FASTCALL, 0x0003E9C0, graffiti::answer_queries, "538BD9578BBB", footprints::queries_answered, nullptr)
// place_spot begins like 0x0003C790 (text) for six bytes (PUSH EBX; PUSH ESI; MOV ESI,[ESP+0xC]); its 7th is
// PUSH EDI. place_spot_by_key begins with the inlined lookup of 0x0003E720 and 0x0003F450, so its bytes run to
// the first jump that differs (JZ +0x0D).
JSRF_ROW(THISCALL, 0x0003EA80, graffiti::place_spot, "53568B74240C57", footprints::spot_placed, nullptr)
JSRF_ROW(THISCALL, 0x0003F3D0, graffiti::place_spot_by_key,
         "8B5424048BC225FF0000008B44810885C0741239909C000000740D",
         footprints::spot_placed_by_key, nullptr)
// Making and removing a spot allocate and free on the heap (spec M11-D3).
JSRF_ROW(THISCALL, 0x0003EE90, graffiti::make_spot, "83EC0853558B", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0003F280, graffiti::remove_spot, "8B4424045356578BF8", nullptr, kKernelCalls)
// The spot group (vtable 0x001CA510) and the spot task (vtable 0x001CA558): the destructors free (the member
// table, the spot) and destroy the task. 0x0003ED40 and 0x0003F760 share their MSVC exception frame's prologue,
// so their bytes run to the vtable they store (C7 06 10 / C7 06 58).
JSRF_ROW(FASTCALL, 0x0003ED40, graffiti::destroy_spot_group,
         "6AFF68A871180064A100000000506489250000000051568BF189742404C70610",
         nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0003FE00, graffiti::delete_spot_group, "568BF1E838EF", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0003EDA0, graffiti::set_group_value, "56578BF98B47", footprints::group_value_set, nullptr)
JSRF_ROW(CDECL, 0x0003EDF0, graffiti::set_group_value_by_id, "8B4424048B0D", footprints::group_value_set_by_id, nullptr)
JSRF_ROW(FASTCALL, 0x0003F760, graffiti::destroy_spot_task,
         "6AFF68A871180064A100000000506489250000000051568BF189742404C70658",
         nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0003FEA0, graffiti::delete_spot_task, "568BF1E8B8F8", nullptr, kKernelCalls)
