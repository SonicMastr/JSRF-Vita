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
JSRF_ROW(THISCALL, 0x00069E10, stage::draw_view_scene, "83EC1056578BF98B", footprints::nothing,
         "draws through the render device's virtual methods: A/B would draw twice (spec M20-D3)")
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
JSRF_ROW(THISCALL, 0x0006E130, stage::find_value, "8B5424048BC22D00", footprints::nothing, nullptr)
