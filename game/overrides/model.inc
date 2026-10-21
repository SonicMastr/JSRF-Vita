// The model area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/model.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// Key-frame tracks (tracks.cpp, spec M20): copies a 0x40-byte pose and replaces its first 0x20 bytes with the tracks
// sampled at a time. The matrix functions it calls write only that pose.
JSRF_ROW(CDECL, 0x0005DC90, model::sample_tracks, "8B44240883EC0C538B18",
         (footprints::object_at_argument<3, sizeof(model::Pose)>), nullptr)
// Vectors (rotation.cpp). Both write only the result they return (their first argument); the math and matrix functions
// they call write nothing else.
JSRF_ROW(STDCALL, 0x00060220, model::axis_angle_quaternion, "83EC10D9442424",
         (footprints::object_at_argument<0, sizeof(matrix::Quaternion)>), nullptr)
JSRF_ROW(STDCALL, 0x0005FDB0, model::perpendicular_unit, "83EC0CD905D0431C00",
         (footprints::object_at_argument<0, sizeof(Vector3)>), nullptr)
// The emitter (emitter.h, blend.cpp). It writes only the live definition's blended fields, which lie between +0x294 and
// +0x45C of the emitter.
JSRF_ROW(FASTCALL, 0x00060E80, model::blend_definitions, "5355568BF1578DBEC00F",
         (footprints::bytes_at_ecx<0x294, 0x1C8>), nullptr)
// The emitter's timelines (timeline.cpp): a particle's scalar, left in ST0 as an unrounded double, and its packed colour.
// Neither writes anything but the sine and cosine's result dword, which is a game global.
JSRF_ROW(THISCALL, 0x000619D0, model::component_value, "D905D0431C00538B5C2408", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x000613F0, model::particle_colour, "83EC085355568BF18B86D41400008B", footprints::nothing, nullptr)
// The emitter each frame (emitter_sort.cpp, emitter_tick.cpp). The depth sort writes only the two sort arrays and the count;
// the tick frees particles in the kernel's heap, which A/B's snapshot cannot roll back.
JSRF_ROW(FASTCALL, 0x00061F10, model::sort_visible_particles, "8B81C803000083EC0C33D2",
         footprints::depths_filled, nullptr)
JSRF_ROW(THISCALL, 0x00060470, model::sort_depths, "53558B6C24105657", footprints::depths_sorted, nullptr)
JSRF_ROW(FASTCALL, 0x000612D0, model::tick_particles, "55568BF18B862C150000", nullptr, kKernelCalls)
JSRF_ROW(FASTCALL, 0x0005FE80, model::fade_by_distance, "83EC10568BF1E835AB15", footprints::emitter_faded, nullptr)
JSRF_ROW(THISCALL, 0x00060300, model::locate_pair, "8B8178070000535633F6",
         (footprints::object_at_argument<3, 4>), nullptr)
JSRF_ROW(STDCALL, 0x00060A40, model::emitter_bytes, "568B742408578BBE5C02", footprints::nothing, nullptr)
// Chains of emitters (emitter_chain.cpp): the setters write one field of each emitter of the chain; the killers kill tasks, and
// the wrappers find the game's manager first.
JSRF_ROW(THISCALL, 0x000606C0, model::set_chain_position, "8B542404568B74240C8DA4",
         footprints::chain_positions_set, nullptr)
JSRF_ROW(THISCALL, 0x00060730, model::set_chain_direction, "8B4424045356578B7C2414",
         footprints::chain_directions_set, nullptr)
JSRF_ROW(THISCALL, 0x000609E0, model::set_chain_blend_factor, "8B5424048B412885C07414EB038D4900399070010000740A8B403085C075F1C208", footprints::chain_blends_set, nullptr)
JSRF_ROW(THISCALL, 0x00060930, model::set_chain_keep_alive, "8B542404578B7C240C",
         footprints::chain_keep_alives_set, nullptr)
JSRF_ROW(THISCALL, 0x000609A0, model::chain_missing, "8B412885C07418", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x00060810, model::kill_chain, "8B4128568BF085F6", nullptr, kKillsTasks)
JSRF_ROW(THISCALL, 0x00060870, model::kill_kind, "578BF98B4728", nullptr, kKillsTasks)
JSRF_ROW(FASTCALL, 0x000608B0, model::kill_all_chains, "538BD9578B7B28", nullptr, kKillsTasks)
JSRF_ROW(CDECL, 0x00060B10, model::set_game_chain_position, "8B0DE0FC220068E8000000E8A01DFBFF",
         footprints::game_chain_positions_set, nullptr)
JSRF_ROW(CDECL, 0x00060B40, model::set_game_chain_direction, "8B0DE0FC220068E8000000E8701DFBFF",
         footprints::game_chain_directions_set, nullptr)
JSRF_ROW(CDECL, 0x00060B70, model::clear_game_chain, "8B0DE0FC220068E8000000E8401DFBFF",
         footprints::game_chain_cleared, nullptr)
JSRF_ROW(CDECL, 0x00060BA0, model::kill_game_chain, "8B0DE0FC220068E8000000E8101DFBFF", nullptr, kKillsTasks)
JSRF_ROW(CDECL, 0x00060C60, model::kill_game_kind, "8B0DE0FC220068E8000000E8501CFBFF", nullptr, kKillsTasks)
JSRF_ROW(CDECL, 0x00060C90, model::kill_game_chains, "8B0DE0FC220068E8000000E8201CFBFF", nullptr, kKillsTasks)
// The particle sprites (sprites.cpp): the texture coordinates of a particle quad and of its triangles. The two functions
// share their first 162 bytes.
JSRF_ROW(THISCALL, 0x0005FAF0, model::write_sprite_quad,
         "83EC085355568BF18B86D4140000578B7C24208B04B8668B90800000000FB7CA85C97505B9010000008BAEB803000085ED896C24207509BD01000000896C24208B9EBC03000085DB7505BB010000006685D2DB442420D83D78451C00D95C2420750B8B8E8C0000008A040FEB2E8B403099F7F98B968C00000002043A8B8E5C07000085C9740A0FB6C099F7FB8AC2EB0B0FB6C83BCB7C04FECB8AC30FB6C099F7FD8B7E",
         footprints::sprite_quad_written, nullptr)
JSRF_ROW(THISCALL, 0x0005FC40, model::write_sprite_triangles,
         "83EC085355568BF18B86D4140000578B7C24208B04B8668B90800000000FB7CA85C97505B9010000008BAEB803000085ED896C24207509BD01000000896C24208B9EBC03000085DB7505BB010000006685D2DB442420D83D78451C00D95C2420750B8B8E8C0000008A040FEB2E8B403099F7F98B968C00000002043A8B8E5C07000085C9740A0FB6C099F7FB8AC2EB0B0FB6C83BCB7C04FECB8AC30FB6C099F7FD8B6E",
         footprints::sprite_triangles_written, nullptr)
// The billboard writers (billboards.cpp): six vertices of 24 bytes at their first argument. ECX is never read, so both bind as
// stdcall.
JSRF_ROW(STDCALL, 0x00060010, model::write_scaled_billboard, "8B54240CD9442410D84A18",
         (footprints::object_at_argument<0, 6 * sizeof(model::BillboardVertex)>), nullptr)
JSRF_ROW(STDCALL, 0x00060120, model::write_axes_billboard, "8B54240C8B442404538B5C240C",
         (footprints::object_at_argument<0, 6 * sizeof(model::BillboardVertex)>), nullptr)
// The animation frame step with an unsigned count (frame.cpp); it writes only the frame, its second argument.
JSRF_ROW(CDECL, 0x0005DF50, model::advance_frame_wide, "D944240C8B4C2408D8018B542404D95C240C8B44240C8901DB",
         (footprints::object_at_argument<1, 4>), nullptr)
