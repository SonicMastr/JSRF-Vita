// The stage area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/stage.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The draw passes (passes.cpp): thiscalls with no stack argument (bound as fastcall of the object). They draw through
// the render device wrapper and the parts' models, so A/B would draw twice.
JSRF_ROW(FASTCALL, 0x0006B6A0, stage::draw_pass_0, "A1D0A11F0083EC48", footprints::nothing,
         "draws through the render device wrapper and the parts' models: A/B would draw twice (spec M20-D3)")
JSRF_ROW(FASTCALL, 0x0006B8F0, stage::draw_pass_1, "A1CCA11F0083EC08", footprints::nothing,
         "draws through the render device wrapper and the parts' models: A/B would draw twice (spec M20-D3)")
JSRF_ROW(FASTCALL, 0x0006BA80, stage::draw_pass_11, "51A1541D2500568B", footprints::nothing,
         "draws through the render device wrapper and the parts' models: A/B would draw twice (spec M20-D3)")
JSRF_ROW(FASTCALL, 0x0006A7C0, stage::draw_pass_8, "A1CCA11F0085C056", footprints::nothing,
         "draws through the render device wrapper and the parts' models: A/B would draw twice (spec M20-D3)")
JSRF_ROW(FASTCALL, 0x0006A770, stage::update_sky_models, "56578BF133FFEB08", footprints::nothing,
         "calls 0x0005E030, not decompiled yet, whose writes no footprint can name")
JSRF_ROW(THISCALL, 0x0006A8D0, stage::sort_pending_pass, "5356578BF98D472C", footprints::pending_sorted, nullptr)
// Visibility (visibility.cpp): they read the stage's blocks through the volume test, and write the mask at +8.
JSRF_ROW(THISCALL, 0x0006A970, stage::update_visibility, "51568BF15733C08D", (footprints::bytes_at_ecx<8, 32>), nullptr)
JSRF_ROW(THISCALL, 0x0006AAA0, stage::find_block_at, "535556578BF98B47", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0006AC10, stage::is_block_visible, "8B44240485C08BD1", footprints::nothing, nullptr)
// Small functions (misc.cpp). The packers are thiscalls that never read ECX (bound as stdcall).
JSRF_ROW(THISCALL, 0x000694A0, stage::float_table_value, "8B44240483F85E73", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0006A960, stage::set_dword_at_04, "8B442404894104C2", (footprints::bytes_at_ecx<4, 4>), nullptr)
JSRF_ROW(STDCALL, 0x0006AD20, stage::pack_unit_colour4, "83EC0C568B742414", footprints::nothing, nullptr)
JSRF_ROW(STDCALL, 0x0006AE30, stage::pack_unit_colour3, "83EC08568B742410", footprints::nothing, nullptr)
// The id table (id_table.cpp). The constructor and destructor reach the CRT's heap, which A/B's snapshot cannot roll back.
JSRF_ROW(FASTCALL, 0x0006E000, stage::construct_id_table, "568BF16800600000", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0006E190, stage::destroy_id_table, "568BF18B460450C7", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0006E0B0, stage::set_value_a, "8B44240483F80A730B8B542408899481EC", (footprints::bytes_at_ecx<0xFEC, 40>), nullptr)
JSRF_ROW(THISCALL, 0x0006E0D0, stage::set_value_b, "8B44240483F80A730B8B54240889948114", (footprints::bytes_at_ecx<0x1014, 40>), nullptr)
JSRF_ROW(THISCALL, 0x0006E0F0, stage::select_a, "8B44240483F80A73068981E4", (footprints::bytes_at_ecx<0xFE4, 4>), nullptr)
JSRF_ROW(THISCALL, 0x0006E110, stage::select_b, "8B44240483F80A73068981E8", (footprints::bytes_at_ecx<0xFE8, 4>), nullptr)
// OFF by default (spec M22-R2: the translation is faster; see render.inc).
JSRF_ROW_OFF(THISCALL, 0x0006E130, stage::find_value, "8B5424048BC22D00", footprints::nothing, nullptr)
// The scene object (scene.cpp, vtable 0x001CB0A0).
JSRF_ROW(THISCALL, 0x000663C0, stage::destroy_scene_object, "F644240401568BF1C706A0", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x00066110, stage::update_scene_slots, "83EC1C8BD15783C8", footprints::nothing,
         "sets a slot of every record of every set for every item: no fixed footprint names them")
JSRF_ROW(THISCALL, 0x00066550, stage::draw_overlay_a, "568BF183BE980000", footprints::nothing,
         "draws through the render device's and the overlay's virtual methods: A/B would draw twice (spec M20-D3)")
JSRF_ROW(THISCALL, 0x00066660, stage::draw_overlay_b, "568BF18B86A40000", footprints::nothing,
         "draws through the render device's and the overlay's virtual methods: A/B would draw twice (spec M20-D3)")
// The volume-set list (ground.cpp, vtable 0x001CB0F0): nodes on the game's heap.
JSRF_ROW(THISCALL, 0x00066990, stage::append_volume_set, "535556576A188BE9", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00066A00, stage::remove_volume_set, "568B7424088B4608", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x00066A40, stage::append_point, "566A1C8BF1E8A63E", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00066A70, stage::remove_point, "8B4424048B501456", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x00066AD0, stage::assign_points_to_sets, "51568B710485F689", footprints::nothing,
         "fills the pair array and every set's slice: the sizes depend on every point and volume")
JSRF_ROW(THISCALL, 0x00066B80, stage::destroy_volume_set_list, "568BF18B461485C0", nullptr, kKernelCalls)
// The ground world (ground.cpp, vtable 0x001CB0F4).
JSRF_ROW(THISCALL, 0x00066BB0, stage::append_ground_set, "83EC0C5356578BD9", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00066CB0, stage::remove_ground_set, "568B7424088B0657", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00066D00, stage::append_probe, "566A588BF1E8E63B", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00066D40, stage::remove_probe, "8B4424048B505056", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x00066D80, stage::update_probes, "83EC24568B710C57", footprints::probes_updated, nullptr)
JSRF_ROW(FASTCALL, 0x00066FF0, stage::first_marked_set_count, "8B410485C0740E8B", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x00067010, stage::destroy_ground_world, "F644240401568BF1C706F4", nullptr, kKernelCalls)
// The animated channels (keyframes.cpp).
JSRF_ROW(THISCALL, 0x00067030, stage::set_channel_animation, "568BF1B9B0FF1E00", (footprints::bytes_at_ecx<0, 0x20>), nullptr)
JSRF_ROW(THISCALL, 0x00067090, stage::channel_values, "51535556578B7C24", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x000671D0, stage::advance_channel, "8B542404D9449110", (footprints::bytes_at_ecx<0, 0x20>), nullptr)
// The animation host (anim_host.cpp, vtable 0x001CB0F8).
JSRF_ROW(FASTCALL, 0x000676A0, stage::reset_header, "8BD15633C0578BBA", footprints::anim_header_reset, nullptr)
JSRF_ROW(THISCALL, 0x00067730, stage::fill_group, "538BD1578BBA4403", footprints::anim_group_filled, nullptr)
JSRF_ROW(STDCALL, 0x00067850, stage::index_table_value, "8B4424048B048568BA1F00C2", nullptr, nullptr)
JSRF_ROW(THISCALL, 0x00067860, stage::set_marks, "8B44240483E8008B", (footprints::bytes_at_ecx<0x688, 0x28>), nullptr)
JSRF_ROW(THISCALL, 0x00067A20, stage::record_address, "8B4424048B048568BA1F008D", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x00067380, stage::header_field, "8B4424048B893C03", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x000673A0, stage::group_field, "8B4424048B848140", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x000678D0, stage::write_save_slot, "83EC0853568BB178", footprints::nothing,
         "encodes the progress object into a save buffer through a pointer: no fixed footprint names its size")
JSRF_ROW(THISCALL, 0x00067940, stage::load_save_slot, "8B4424048B8C817C", footprints::nothing, nullptr)
JSRF_ROW(FASTCALL, 0x00067960, stage::first_save_marker, "8B817806000085C0", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x00067E70, stage::destroy_anim_host, "568BF1E808FBFFFF", nullptr,
         "runs 0x00067980 (not decompiled: it has an exception frame), which frees the host's buffers, then frees the host")
// The navigation of the animation host's cursor (anim_host.cpp): writes the cursor in the header.
JSRF_ROW(FASTCALL, 0x000685E0, stage::select_previous, "8B81A800000083E8005657", footprints::anim_header_reset, nullptr)
JSRF_ROW(FASTCALL, 0x000686D0, stage::select_next, "8B81A800000083E8005356", footprints::anim_header_reset, nullptr)
JSRF_ROW(FASTCALL, 0x000687D0, stage::step_back, "8B81A800000083E8005674", footprints::anim_header_reset, nullptr)
JSRF_ROW(FASTCALL, 0x000688B0, stage::step_forward, "8B81A800000083E8005374", footprints::anim_header_reset, nullptr)
// The handle table (handle_table.cpp).
JSRF_ROW(FASTCALL, 0x000694C0, stage::build_handle_table, "5556576A04680030", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x000696B0, stage::resolve_handles, "83EC085355568BE9", footprints::nothing,
         "resolves handles through the render device wrapper's virtual methods: A/B would call them twice (spec M20-D3)")
// The mesh drawing object (mesh_draw.cpp, vtable 0x001CC12C).
JSRF_ROW(FASTCALL, 0x00069A30, stage::construct_mesh_draw, "568BF1E8C8E6FDFF", (footprints::object_at_ecx<sizeof(stage::MeshDraw)>), nullptr)
JSRF_ROW(FASTCALL, 0x00069CC0, stage::release_buffers, "568BF18B460885C0", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x00069D10, stage::submit_part, "568BF1F646240257", footprints::nothing,
         "gives the device and the object's slot 0x20 the parts: virtual calls A/B would make twice (spec M20-D3)")
JSRF_ROW(THISCALL, 0x00069D70, stage::draw_parts_at_height, "55568BF18B461C33ED85C0578B7E087635", footprints::nothing,
         "draws through the device's virtual methods: A/B would draw twice (spec M20-D3)")
JSRF_ROW(THISCALL, 0x00069DC0, stage::draw_parts, "55568BF18B461C33ED85C0578B7E087631", footprints::nothing,
         "draws through the device's virtual methods: A/B would draw twice (spec M20-D3)")
// The position registry (registry.cpp, vtable 0x001CC618).
JSRF_ROW(FASTCALL, 0x0006DA80, stage::construct_position_registry, "8BC18D8804080000", (footprints::object_at_ecx<sizeof(stage::PositionRegistry)>), nullptr)
JSRF_ROW(THISCALL, 0x0006DAE0, stage::add_entry, "56576A5C8BF1E805", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0006DB80, stage::find_entry, "8B5424048BC225FF0000008B44810485C0740C", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x0006DEB0, stage::set_entry_active, "8B5424048BC225FF0000008B44810485C07416", footprints::nothing,
         "writes the entry its id names, anywhere in the heap: no fixed footprint")
JSRF_ROW(THISCALL, 0x0006DF30, stage::remove_entry, "8B5424048BC225FF0000008B44810485C0746D", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0006DFC0, stage::set_entry_position, "8B5424048BC225FF0000008B44810485C07423", footprints::nothing,
         "writes the entry its id names, anywhere in the heap: no fixed footprint")
JSRF_ROW(FASTCALL, 0x0006DBB0, stage::clear_listeners, "8D810C08000033D2", footprints::nothing,
         "clears the counts of every entry on the list, which no fixed footprint names")
JSRF_ROW(FASTCALL, 0x0006DBE0, stage::match_listeners, "83EC5056578BF98B", footprints::nothing,
         "writes every listener and the entries they choose, which no fixed footprint names")
// The id table's references (id_table.cpp) and the device slot helpers (device_slots.cpp).
JSRF_ROW(THISCALL, 0x0006E7B0, stage::release_id, "8B542404568BF18B", footprints::nothing,
         "calls slot 0x3C of the render device wrapper and relinks nodes anywhere in the heap: A/B would call it twice (spec M20-D3)")
JSRF_ROW(THISCALL, 0x0006E860, stage::acquire_ids, "81EC900100005355", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0006E8D0, stage::release_ids, "538B5C24088B0355", nullptr, kKernelCalls)
// 0x0006EA90 (stage::acquire_slot, device_slots.cpp) has no row: the wrapper's slot +0x40 it calls copies a part-filled
// buffer of its stack into the heap (AGENTS "Recompiling game code"), so what it stores depends on the stack bytes the
// original's frame leaves below it, which a decompiled caller does not (integration_diff diverged at frame 16 in the
// heap, 2026-10-21, tools/bisect_replacements.py). Its translation runs; the C++ and its tests stay.
JSRF_ROW(STDCALL, 0x0006EAE0, stage::release_slot, "568B74240881FE0010", nullptr,
         "calls slot 0x44 of the render device wrapper: A/B would call it twice (spec M20-D3)")
JSRF_ROW(STDCALL, 0x0006EBB0, stage::aligned_malloc, "8B4424045683C014", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0006EBE0, stage::aligned_free, "8B4424048B48FC51", nullptr, kKernelCalls)
JSRF_ROW(STDCALL, 0x0006E970, stage::relocate_block, "8B4424048B480455", nullptr,
         "relocates a whole loaded block in place: its size depends on the block, which no fixed footprint names")
JSRF_ROW(THISCALL, 0x0006E950, stage::destroy_1cc620, "F644240401568BF1C70620", nullptr, kKernelCalls)
