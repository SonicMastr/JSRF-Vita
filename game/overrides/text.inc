// The text area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/text.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The printer's lookups: methods that never read `this`, so they bind as stdcall (the callee pops the same
// stack arguments). They take no pointer and write nothing.
JSRF_ROW(STDCALL, 0x0003C730, text::double_byte_kind, "668B44240466", nullptr, nullptr)
// 7 bytes: graffiti's 0x0003EA80 begins with the same six (PUSH EBX; PUSH ESI; MOV ESI,[ESP+0xC]).
JSRF_ROW(STDCALL, 0x0003C790, text::find_double_byte, "53568B74240C83", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x0003C830, text::find_kanji, "8B15888B1F00", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x0003C860, text::find_single_byte, "5355668B6C24", nullptr, nullptr)
// The printer's methods (thiscall). It is on the heap (0x0007BF5A), so the footprints name the current layer's
// colour or glyph lists, the caller's glyph, or layer 0's scale, which measure sets and puts back.
JSRF_ROW(THISCALL, 0x0003C8D0, text::set_colour, "8B44240483F807", footprints::text_colour, nullptr)
JSRF_ROW(THISCALL, 0x0003CA20, text::add_double_byte_glyph, "518B54240853", footprints::text_layer_lists, nullptr)
JSRF_ROW(THISCALL, 0x0003CBC0, text::add_single_byte_glyph, "8B442404D905", footprints::text_layer_lists, nullptr)
JSRF_ROW(THISCALL, 0x0003D370, text::layout_glyph,
         "5153558BE98B",
         (footprints::object_at_argument<1, sizeof(text::Glyph)>), nullptr)
JSRF_ROW(THISCALL, 0x0003D2D0, text::single_byte_width, "8B4424045657", footprints::nothing, nullptr)
// "83EC0C568B7424" is also how 0x000C1F20 (objects.inc) begins; the next byte differs.
JSRF_ROW(THISCALL, 0x0003D680, text::measure, "83EC0C568B74241857", (footprints::bytes_at_ecx<0x4B100, 8>), nullptr)
// The cdecl functions that find the printer (task 0x1166) in the task table. Their first bytes are the same
// up to the task id's PUSH; layout_glyph_in_game and print_in_game (0x0003D5D0, below) differ only at the
// lookup's CALL displacement.
JSRF_ROW(CDECL, 0x0003D650, text::layout_glyph_in_game,
         "8B0DE0FC22006866110000E860",
         (footprints::object_at_argument<1, sizeof(text::Glyph)>), nullptr)
JSRF_ROW(CDECL, 0x0003D750, text::measure_in_game, "518B0DE0FC22", footprints::game_printer_scale, nullptr)
// The checkpoints and the light.
JSRF_ROW(THISCALL, 0x0003BD80, text::take_checkpoint, "8B41443B4424", footprints::checkpoint_at_cursor, nullptr)
// The cdecl functions that find the checkpoints (task 0x19B5). They are the same up to the call to the task
// lookup, so each row runs into the call's displacement until it differs from every other's. Only the first
// writes the object, and the fourth the caller's vector; the rest read.
JSRF_ROW(CDECL, 0x0003BE90, text::take_checkpoint_in_game,
         "8B0DE0FC220068B5190000E8206A",
         footprints::game_checkpoint_at_cursor, nullptr)
JSRF_ROW(CDECL, 0x0003BEC0, text::count_checkpoints_with_key_a, "8B0DE0FC220068B5190000E8F0", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0003BF00, text::count_checkpoints_with_key_b, "8B0DE0FC220068B5190000E8B0", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0003BF40, text::current_checkpoint_position,
         "8B0DE0FC220068B5190000E870",
         (footprints::object_at_argument<0, 12>), nullptr)
JSRF_ROW(CDECL, 0x0003BF90, text::checkpoint_cursor, "8B0DE0FC220068B5190000E82069", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0003BFB0, text::all_checkpoints_taken, "8B0DE0FC220068B5190000E800", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0003BFE0, text::checkpoints_left, "8B0DE0FC220068B5190000E8D0", nullptr, nullptr)
JSRF_ROW(CDECL, 0x0003C010, text::checkpoint_key_a, "8B0DE0FC220068B5190000E8A0", nullptr, nullptr)
JSRF_ROW(FASTCALL, 0x0003E450, text::update_light, "83EC10535657", footprints::light_vectors, nullptr)
// The folded setters (thiscall). They differ only at their seventh byte (the field's offset).
JSRF_ROW(THISCALL, 0x0003E430, common::set_dword_at_44, "8B442404894144", (footprints::bytes_at_ecx<0x44, 4>), nullptr)
JSRF_ROW(THISCALL, 0x0003E440, common::set_dword_at_48, "8B442404894148", (footprints::bytes_at_ecx<0x48, 4>), nullptr)
// Printing (printer_text.cpp): the current layer's glyph lists and settings.
JSRF_ROW(THISCALL, 0x0003CE10, text::print_spots_left, "83EC088B4424", footprints::printer_layer, nullptr)
JSRF_ROW(THISCALL, 0x0003CF20, text::print_text, "83EC0856578B", footprints::printer_layer, nullptr)
JSRF_ROW(THISCALL, 0x0003D170, text::print, "8B8130B10400", footprints::printer_layer, nullptr)
JSRF_ROW(CDECL, 0x0003D5D0, text::print_in_game, "8B0DE0FC22006866110000E8E0", footprints::game_printer_layer, nullptr)
// The checkpoints' task methods (checkpoints_task.cpp). The destructors free through the CRT (spec M11-D3).
JSRF_ROW(FASTCALL, 0x0003BB10, text::destroy_checkpoints, "6AFF68287118", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x0003C040, text::delete_checkpoints, "568BF1E8C8FA", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x0003BBA0, text::update_checkpoints, "5153568BF18B46", footprints::checkpoints_updated, nullptr)
JSRF_ROW(FASTCALL, 0x0003BC80, text::animate_checkpoints, "53568BF18B46", footprints::checkpoint_entries, nullptr)
JSRF_ROW(CDECL, 0x0003BE60, text::kill_checkpoints_in_game, "8B0DE0FC220056", nullptr, kKillsSubtree)
// The light's task methods (light_task.cpp).
JSRF_ROW(THISCALL, 0x0003E5F0, text::construct_light, "8B44240C8B542404", footprints::light_constructed, nullptr)
JSRF_ROW(FASTCALL, 0x0003E420, text::destroy_light, "C701C8A41C00", footprints::task_destroyed, nullptr)
JSRF_ROW(THISCALL, 0x0003E640, text::delete_light, "568BF1E8D8FD", nullptr, kKernelCalls)
// The drawing object with a random phase (phased_draw_object.cpp): its 0xA0 bytes; the generator it steps
// (0x00251F28) is a game global.
JSRF_ROW(FASTCALL, 0x0003D790, text::construct_phased_draw_object,
         "6AFF68887118",
         footprints::object_at_ecx<sizeof(text::PhasedDrawObject)>, nullptr)
