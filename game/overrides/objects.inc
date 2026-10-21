// The object classes' decompiled functions (game/src/objects/), each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per function. The
// hybrid host's table expands it into replacements (game/hybrid/src/rows/objects.cpp), the native host into adapters
// over the translation (host_native/runtime/game_overrides.cpp).
// The member host (members.cpp): its update, late update and draw (slots +4, +8 and +0xC of the class with vtable
// 0x001CDD60). The methods with no stack argument are fastcall rows of the host. Each calls its members' virtual methods.
JSRF_ROW(FASTCALL, 0x000C39E0, objects::update_members, "568B714485F67429", nullptr, kCallsMethods)
JSRF_ROW(FASTCALL, 0x000C3A20, objects::late_update_members, "568B714485F67434", nullptr, kCallsMethods)
// 0x000C3A60 (objects::draw_members, members.cpp) has no row: the native billboard group owns its slot
// (host_native/runtime/billboard_group.h, spec M18-D8), hand-optimized, and steps aside for any other override; with
// the row on, the title's game thread lost it (p39 against p31 on the device, 2026-10-21). The C++ and its tests stay.
// The anchor table's gather (only decompiled functions and the matrix stack).
JSRF_ROW(FASTCALL, 0x000C3BE0, objects::gather_anchors, "83EC10535556", footprints::anchors_gathered, nullptr)
// The members (members.cpp). update_member runs the method of its state's vtable slot (the thunks of 0x00215E50).
JSRF_ROW(FASTCALL, 0x000C2480, objects::update_member, "53568BF133DB", nullptr, kCallsMethods)
JSRF_ROW(FASTCALL, 0x000C2AA0, objects::member_faces_anchor, "83EC148B15EC", (footprints::bytes_at_ecx<0x5C, 4>), nullptr)
JSRF_ROW(FASTCALL, 0x000C2560, objects::draw_member, "568BF18B4678", nullptr, kDraws)
// The three frame-stepping states. 0x000C3350 and 0x000C33C0 begin with the same 21 bytes.
JSRF_ROW(FASTCALL, 0x000C30C0, objects::advance_frame_wrapping, "51D981800000", (footprints::bytes_at_ecx<0x80, 4>), nullptr)
JSRF_ROW(FASTCALL, 0x000C3350, objects::advance_frame_to_end, "51F64130017509C741340000000059C38B",
         (footprints::bytes_at_ecx<0x34, 0x50>), nullptr)
JSRF_ROW(FASTCALL, 0x000C33C0, objects::advance_frame_when_flagged, "51F64130017509C741340000000059C3D9",
         (footprints::bytes_at_ecx<0x34, 0x50>), nullptr)
// The task-table loops (records.cpp). 0x000B1290 and 0x000B5E70 differ only in the table and the type's offset.
JSRF_ROW(FASTCALL, 0x000B1290, objects::update_records,
         "568BF18B46485733FF85C0762B5333DB8B46448B0C1803C385C9740D8B5004", nullptr, kCallsMethods)
JSRF_ROW(FASTCALL, 0x000B12D0, objects::late_update_records, "5355568BF18B46", nullptr, kCallsMethods)
JSRF_ROW(FASTCALL, 0x000B5E70, objects::update_wide_records,
         "568BF18B46485733FF85C0762B5333DB8B46448B0C1803C385C9740D8B5010", nullptr, kCallsMethods)
// Tracks and peers (tracks.cpp).
JSRF_ROW(THISCALL, 0x000B45A0, objects::interpolate_track, "558BEC83E4F0", nullptr, kCallsMethods)
JSRF_ROW(THISCALL, 0x000B3F40, objects::peer_outranks, "53558B6C240C", footprints::nothing, nullptr)
// Single functions (misc.cpp).
JSRF_ROW(FASTCALL, 0x000AD340, objects::accumulate_travel, "83EC0C568BF1", (footprints::bytes_at_ecx<0x204, 4>), nullptr)
JSRF_ROW(CDECL, 0x000B9B50, objects::classify_view_depth, "8B4C24048B410C", nullptr,
         "calls the render device's slot +0x9C, which may write what no footprint names (spec M20-D3)")
JSRF_ROW(CDECL, 0x000B9C20, objects::find_node_by_countdown, "568B74240C8B", (footprints::object_at_argument<1, 4>), nullptr)
JSRF_ROW(STDCALL, 0x000C1300, objects::rotate_unit_vector, "56E8FA960F00", footprints::unit_vector_rotated, nullptr)
// 0x000C1F20 begins like text::measure (0x0003D680), which therefore has a longer prefix (text.inc).
JSRF_ROW(STDCALL, 0x000C1F20, objects::turn_toward, "83EC0C568B7424188B", footprints::angles_turned, nullptr)
