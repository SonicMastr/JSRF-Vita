// The media area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/media.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// The talk table lookup (cdecl, no pointers) and the type-8 handlers (thiscall). begin and release allocate and
// free, so lockstep checks them (spec M11-D3).
JSRF_ROW(CDECL, 0x00038860, media::talk_table_index, "8B0D68EB1E00", nullptr, nullptr)
JSRF_ROW(THISCALL, 0x00038460, media::talk_begin, "53558BD98B83", nullptr, kKernelCalls)
// talk_get and talk_is_loaded (0x00038B10) share the list walk; their bytes run to where they part: talk_get
// reads its part argument (8B 44), talk_is_loaded the found event (8B 01).
JSRF_ROW(THISCALL, 0x00038B50, media::talk_get,
         "8B818415000081C18415000085C074148B5424043910740C8D88D0000000" "8B0185C075F08B44",
         nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038B10, media::talk_is_loaded,
         "8B818415000081C18415000085C074148B5424043910740C8D88D0000000" "8B0185C075F08B01",
         nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038B90, media::talk_release, "518B81841500", nullptr, kKernelCalls)
// Type 24, the mark textures. is_loaded and get differ from each other (and from the title's) only in their 7th
// byte: is_loaded returns (C2), get tests (85).
JSRF_ROW(THISCALL, 0x00038DA0, media::mark_begin, "8B54240433C0", (footprints::bytes_at_ecx<0x1878, 0xC>), nullptr)
JSRF_ROW(THISCALL, 0x00038DC0, media::mark_is_loaded, "8B8178180000C2", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038DD0, media::mark_get, "8B817818000085", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038E90, media::mark_release, "8B8174180000", nullptr, kKernelCalls)
// Type 20, the title.
JSRF_ROW(THISCALL, 0x00038EB0, media::title_begin, "C78174170000", (footprints::bytes_at_ecx<0x1774, 4>), nullptr)
JSRF_ROW(THISCALL, 0x00038ED0, media::title_is_loaded, "8B8170170000C2", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038EE0, media::title_get, "8B817017000085", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00038F10, media::title_parse, "83EC08538B5C", nullptr, kKernelCalls)
// Type 22, the logo: the three start with the same CMP [ECX+0x17E8],2 (7 bytes).
JSRF_ROW(THISCALL, 0x00039740, media::logo_begin,
         "83B9E8170000021BC083",
         (footprints::bytes_at_ecx<0x17EC, 4>), nullptr)
JSRF_ROW(THISCALL, 0x00039760, media::logo_is_loaded, "83B9E8170000021BC040", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00039770, media::logo_get, "83B9E81700000272", nothing, nullptr)
// The zone list at 0x001EFC74. add_probe and update_probes take no stack arguments: FASTCALL of f(self).
JSRF_ROW(THISCALL, 0x00039920, media::add_zone, "53565768CC00", nullptr, kKernelCalls)
JSRF_ROW(THISCALL, 0x000399C0, media::remove_zone, "8B4424048B90", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x00039A10, media::add_probe, "566A4C8BF1E8", nullptr, kKernelCalls)
// The checkpoints' update (0x0003BBA0, rows/text.cpp) has the same first 6 bytes: they differ at the 7th.
JSRF_ROW(FASTCALL, 0x00039A80, media::update_probes, "5153568BF18B5E", footprints::probes_of_zone_list_at_ecx, nullptr)
JSRF_ROW(THISCALL, 0x00039B30, media::destroy_zone_list, "F644240401568BF1C70668", nullptr, kKernelCalls)
// Outside S1: the point-in-volume test (cdecl) and the part-table relocation (stdcall) the batch's functions
// call.
JSRF_ROW(CDECL, 0x0004A6F0, media::point_in_volume, "83EC0C538B5C", nothing, nullptr)
JSRF_ROW(STDCALL, 0x0006EA40, media::relocate_parts,
         "8B4C24048B4104",
         footprints::part_table_at_first_argument, nullptr)
// Folded functions (spec M12-D8). read_dword_at_0 is 3 bytes long; its row runs into the padding after it
// (spec M12-D5).
JSRF_ROW(FASTCALL, 0x00043700, common::read_dword_at_0, "8B01C3909090", nothing, nullptr)
JSRF_ROW(THISCALL, 0x00039A40, common::remove_node_of_list_at_0c, "8B4424048B5044", nullptr, kKernelCalls)
// Integer stereo decoder (M16-D5): prefix checked against all existing rows;
// original 0x00144F60 has eight cdecl dwords and plain RET on both exits.
JSRF_ROW(CDECL, 0x00144F60, media::decode_stereo_nibbles, "83EC248B4C", footprints::nibble_decoder_outputs, nullptr)
