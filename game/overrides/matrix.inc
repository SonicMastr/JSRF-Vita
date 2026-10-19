// The matrix area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/matrix.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// MMATRIX, the matrix stack (game/src/matrix/, spec M9 §4). The bytes are each original's own, up to the first
// byte no other row starts with, so a row given the wrong address fails the host's check: load_identity and
// reset_rotation differ only at their 60th byte (one stores row 3, the other returns).
JSRF_ROW(CDECL, 0x001BA8A0, matrix::load_identity,
         "A1044C26008B000F18000F184020B900000000BA0000803F891089480489480889480C894810"
         "89501489481889481C89482089482489502889482C894830",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BA8F0, matrix::load, "A1044C26008B000F18000F184020F7", footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BA950, matrix::store, "0F18010F184120", footprints::matrix_at_ecx, nullptr)
JSRF_ROW(CDECL, 0x001BA9B0, matrix::current_matrix, "A1044C26008B00C3", nullptr, nullptr)
JSRF_ROW(CDECL, 0x001BA9C0, matrix::push, "8B15044C26008B028BC8", footprints::next_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BAA00, matrix::push_identity, "8B15044C26008B020F18", footprints::next_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BAA50, matrix::pop, "A1044C26008B0883E940", footprints::current_cell, nullptr)
JSRF_ROW(CDECL, 0x001BB3D0, matrix::reset_rotation,
         "A1044C26008B000F18000F184020B900000000BA0000803F891089480489480889480C894810"
         "89501489481889481C89482089482489502889482CC3",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BB410, matrix::get_translation, "A1044C26008B00D94030", footprints::vector3_at_ecx, nullptr)
JSRF_ROW(FASTCALL, 0x001BB430, matrix::set_translation, "A1044C26008B0085C97412", footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB5E0, matrix::transpose, "A1044C26008B008B4804", footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB750, matrix::save_stack, "A1044C26008B0D084C2600", nullptr, nullptr)
JSRF_ROW(STDCALL, 0x001BB780, matrix::restore_stack, "8B44240466837802007525", footprints::nothing, nullptr)
JSRF_ROW(CDECL, 0x001BAA60, matrix::translate, "A1044C26008B00F30F10442404F3", footprints::current_matrix, nullptr)
// translate_by, translate_back_by and scale_by load their vector the same way and first differ at their 46th
// byte (ADDPS, MOVAPS to a scratch register, or MOVAPS to row 0).
JSRF_ROW(FASTCALL, 0x001BAAA0, matrix::translate_by,
         "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900" "0F5948100F5950200F58",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BAAE0, matrix::translate_back_by,
         "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900" "0F5948100F5950200F28",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB630, matrix::translate_x,
         "A1044C26008B00F30F104424040FC6C0000F5900",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB650, matrix::translate_y,
         "A1044C26008B00F30F104424040FC6C0000F594010",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB670, matrix::translate_z,
         "A1044C26008B00F30F104424040FC6C0000F594020",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB230, matrix::scale, "A1044C2600F30F10442404F3", footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BB270, matrix::scale_by,
         "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900" "0F5948100F5950200F29",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB2B0, matrix::scale_uniform, "A1044C2600F30F104424040F", footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB960, matrix::scale_x,
         "A1044C2600F30F104424048B000FC6C0000F5900",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB980, matrix::scale_y,
         "A1044C2600F30F104424048B000FC6C0000F594010",
         footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB9A0, matrix::scale_z,
         "A1044C2600F30F104424048B000FC6C0000F594020",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BAB20, matrix::transform_point, "A1044C26008B0085D2", footprints::vector3_at_ecx, nullptr)
JSRF_ROW(FASTCALL, 0x001BAC00, matrix::transform_vector, "A1044C26008B00F30F1002", footprints::vector3_at_ecx, nullptr)
JSRF_ROW(FASTCALL, 0x001BABA0, matrix::transform_points, "5356578B018B", footprints::point_batch_outputs, nullptr)
// rotate_y and rotate_z differ only at their 55th byte (which row the sine multiplies).
JSRF_ROW(FASTCALL, 0x001BB2E0, matrix::rotate_x, "85C9744AA104", footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BB330, matrix::rotate_y,
         "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
         "C6C0000FC6C9000F28D00F28D90F59000F594820",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BB380, matrix::rotate_z,
         "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
         "C6C0000FC6C9000F28D00F28D90F59000F594810",
         footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BAC50, matrix::rotate_xyz, "8B018B51048B", footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BAC70, matrix::rotate_axis, "8BC18B15B0E5", footprints::current_and_scratch, nullptr)
JSRF_ROW(FASTCALL, 0x001BB7C0, matrix::rotate_quaternion, "8B15044C26008BC1", footprints::current_and_scratch, nullptr)
JSRF_ROW(FASTCALL, 0x001BADB0, matrix::multiply_left, "A1044C26008B000F28", footprints::current_matrix, nullptr)
JSRF_ROW(FASTCALL, 0x001BAE90, matrix::multiply_right, "A1044C26008B000F10", footprints::current_matrix, nullptr)
// MMATRIX's look-at, inverse and Euler angles (game/src/matrix/derived.cpp, spec M10 §4).
JSRF_ROW(FASTCALL, 0x001BAF70, matrix::look_at,
         "A1044C26008B00F30F1040",
         footprints::current_and_rotation_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB460, matrix::invert, "A1044C26008B000F57", footprints::current_matrix, nullptr)
JSRF_ROW(CDECL, 0x001BB9C0, matrix::matrix_angles, "51A1044C2600", footprints::three_dwords_at_first_argument, nullptr)
// The stack's create and destroy, which allocate its block with VirtualAlloc (spec M11 §4 item 10). create_stack
// first differs from collision::move_point_set at its seventh byte (INC ESI, or TEST ESI,ESI).
JSRF_ROW(STDCALL, 0x001BB690, matrix::create_stack, "55568B74240C46", nullptr, kKernelCalls)
JSRF_ROW(CDECL, 0x001BB720, matrix::destroy_stack, "A10C4C260056", nullptr, kKernelCalls)
