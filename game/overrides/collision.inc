// The collision area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/collision.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The seven list appends (0x00016200-0x00016320) differ from one another at their second or third byte, the last
// link's offset (MOV EDX,[ECX] for 0x00016200, then MOV EDX,[ECX+0x04] ... [ECX+0x28]).
JSRF_ROW(THISCALL, 0x00016200, collision::add_node_to_list_0, "8B118B442404", footprints::collision_node_added_0, nullptr)
JSRF_ROW(THISCALL, 0x00016220, collision::add_node_to_list_1, "8B51048B4424", footprints::collision_node_added_1, nullptr)
JSRF_ROW(THISCALL, 0x00016240, collision::add_node_to_list_2, "8B51088B4424", footprints::collision_node_added_2, nullptr)
JSRF_ROW(THISCALL, 0x00016260, collision::add_record_to_list_3, "8B510C8B4424", footprints::collision_record_added,
         nullptr)
JSRF_ROW(THISCALL, 0x000162A0, collision::add_entry, "8B51208B4424", footprints::collision_entry_added, nullptr)
JSRF_ROW(THISCALL, 0x000162E0, collision::add_entry_to_list_5, "8B51248B4424", footprints::collision_entry_added_5,
         nullptr)
JSRF_ROW(THISCALL, 0x00016320, collision::add_entry_to_list_6, "8B51288B4424", footprints::collision_entry_added_6,
         nullptr)
// It frees, through the CRT's heap (spec M11-D3).
JSRF_ROW(STDCALL, 0x00019760, collision::free_block, "8B44240450E8", nullptr, kKernelCalls)
// The collision tree (game/src/collision/tree.cpp, plan M18 T6.1), bottom-up: the box helpers, the point-set move, the
// walk and its entry. Methods of the world that never read ECX, bound as stdcall (collision.h). The box helpers write
// only the box; the others' footprints are in footprints_support.cpp. box_of_two_points and box_of_three_points first
// differ at their sixth byte (PUSH ESI, or MOV EBX,[ESP+0x10]); box_of_points, move_tree and
// progress::get_counter_and_seconds at their eighth (JE rel32, PUSH EDI, or JE rel8), and move_tree and task::kill_list
// at their twelfth (JE +0x44, or +0x40).
JSRF_ROW(STDCALL, 0x00017CC0, collision::box_of_points, "568B74240885F60F",
         (footprints::object_at_argument<0, sizeof(collision::Box)>), nullptr)
JSRF_ROW(STDCALL, 0x00017A50, collision::box_of_two_points, "8B4424085356",
         (footprints::object_at_argument<0, sizeof(collision::Box)>), nullptr)
JSRF_ROW(STDCALL, 0x00017BC0, collision::box_of_three_points, "8B442408538B",
         (footprints::object_at_argument<0, sizeof(collision::Box)>), nullptr)
// It first differs from matrix::create_stack at its seventh byte (TEST ESI,ESI, or INC ESI).
JSRF_ROW(STDCALL, 0x0001B3A0, collision::move_point_set, "55568B74240C85", footprints::collision_point_set_moved, nullptr)
JSRF_ROW(STDCALL, 0x0001D7B0, collision::move_tree, "568B74240885F6578BF97444", footprints::collision_tree_moved, nullptr)
JSRF_ROW(STDCALL, 0x0001D940, collision::move_tree_at, "8B4424048B10", footprints::collision_tree_at_moved, nullptr)
