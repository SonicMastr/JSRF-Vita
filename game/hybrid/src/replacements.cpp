// The table of game-function replacements (spec M7-D2). Add a row for every decompiled function that replaces its
// original; the host checks each row's bytes and patches a JMP over them (host/patch/game_replacements.cpp).
#include "game/hybrid/replacements.h"

#include <cstring>

#include "math/math.h"
#include "matrix/matrix.h"
#include "footprints.h"
#include "rng.h"
#include "xapi/heap.h"
#include "xapi/virtual_memory.h"
#include "crt/malloc.h"

namespace game {
namespace {

// Why A/B cannot compare a heap row, or a row that allocates through it (spec M11-D3); the hash compare of
// integration_diff checks it instead.
constexpr const char* kKernelCalls = "it reserves, commits or releases memory in the kernel, which A/B's snapshot "
                                     "cannot roll back";
constexpr const char* kFreeLists = "it relinks free-list neighbours anywhere in the heap, which no footprint can bound";

}  // namespace

const std::vector<Replacement>& replacements() {
    static const std::vector<Replacement> table = {
        // The random number generator (rng.h). The bytes are the originals' own, from the XBE: rng_seed whole, and
        // rng_next15 and rng_next_unit up to their masks, where the two (which share the LCG step) first differ.
        JSRF_REPLACE(0x0014C2A0, rng_seed, "8B442404A38CE52200C3"),
        JSRF_REPLACE(0x0014C2B0, rng_next15, "A18CE522006BC05583C07FA38CE5220025FF7F0000C3"),
        JSRF_REPLACE(0x0014C2D0, rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600"),
        JSRF_REPLACE_PLANTED(0x0014C2D0, planted_rng_next_unit, "A18CE522006BC05583C07FA38CE5220025FFFF0000A3B44B2600"),

        // MMATRIX, the matrix stack (game/src/matrix/, spec M9 §4). The bytes are each original's own, up to the first
        // byte no other row starts with, so a row given the wrong address fails the host's check: load_identity and
        // reset_rotation differ only at their 60th byte (one stores row 3, the other returns).
        with_footprint(JSRF_REPLACE(0x001BA8A0, matrix::load_identity,
                                    "A1044C26008B000F18000F184020B900000000BA0000803F891089480489480889480C894810"
                                    "89501489481889481C89482089482489502889482C894830"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BA8F0, matrix::load, "A1044C26008B000F18000F184020F7"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BA950, matrix::store, "0F18010F184120"),
                       footprints::matrix_at_ecx),
        JSRF_REPLACE(0x001BA9B0, matrix::current_matrix, "A1044C26008B00C3"),
        with_footprint(JSRF_REPLACE(0x001BA9C0, matrix::push, "8B15044C26008B028BC8"), footprints::next_matrix),
        with_footprint(JSRF_REPLACE(0x001BAA00, matrix::push_identity, "8B15044C26008B020F18"),
                       footprints::next_matrix),
        with_footprint(JSRF_REPLACE(0x001BAA50, matrix::pop, "A1044C26008B0883E940"), footprints::current_cell),
        with_footprint(JSRF_REPLACE(0x001BB3D0, matrix::reset_rotation,
                                    "A1044C26008B000F18000F184020B900000000BA0000803F891089480489480889480C894810"
                                    "89501489481889481C89482089482489502889482CC3"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB410, matrix::get_translation, "A1044C26008B00D94030"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB430, matrix::set_translation, "A1044C26008B0085C97412"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB5E0, matrix::transpose, "A1044C26008B008B4804"),
                       footprints::current_matrix),
        JSRF_REPLACE(0x001BB750, matrix::save_stack, "A1044C26008B0D084C2600"),
        with_footprint(JSRF_REPLACE_STDCALL(0x001BB780, matrix::restore_stack, "8B44240466837802007525"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE(0x001BAA60, matrix::translate, "A1044C26008B00F30F10442404F3"),
                       footprints::current_matrix),
        // translate_by, translate_back_by and scale_by load their vector the same way and first differ at their 46th
        // byte (ADDPS, MOVAPS to a scratch register, or MOVAPS to row 0).
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAAA0, matrix::translate_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F58"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAAE0, matrix::translate_back_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F28"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB630, matrix::translate_x, "A1044C26008B00F30F104424040FC6C0000F5900"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB650, matrix::translate_y, "A1044C26008B00F30F104424040FC6C0000F594010"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB670, matrix::translate_z, "A1044C26008B00F30F104424040FC6C0000F594020"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB230, matrix::scale, "A1044C2600F30F10442404F3"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB270, matrix::scale_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F29"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB2B0, matrix::scale_uniform, "A1044C2600F30F104424040F"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB960, matrix::scale_x, "A1044C2600F30F104424048B000FC6C0000F5900"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB980, matrix::scale_y, "A1044C2600F30F104424048B000FC6C0000F594010"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB9A0, matrix::scale_z, "A1044C2600F30F104424048B000FC6C0000F594020"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAB20, matrix::transform_point, "A1044C26008B0085D2"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC00, matrix::transform_vector, "A1044C26008B00F30F1002"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BABA0, matrix::transform_points, "5356578B018B"),
                       footprints::point_batch_outputs),
        // rotate_y and rotate_z differ only at their 55th byte (which row the sine multiplies).
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB2E0, matrix::rotate_x, "85C9744AA104"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB330, matrix::rotate_y,
                                             "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
                                             "C6C0000FC6C9000F28D00F28D90F59000F594820"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB380, matrix::rotate_z,
                                             "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
                                             "C6C0000FC6C9000F28D00F28D90F59000F594810"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC50, matrix::rotate_xyz, "8B018B51048B"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC70, matrix::rotate_axis, "8BC18B15B0E5"),
                       footprints::current_and_scratch),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB7C0, matrix::rotate_quaternion, "8B15044C26008BC1"),
                       footprints::current_and_scratch),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BADB0, matrix::multiply_left, "A1044C26008B000F28"),
                       footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAE90, matrix::multiply_right, "A1044C26008B000F10"),
                       footprints::current_matrix),
        // The math library's vectors (game/src/math/vector.cpp, spec M10 §4).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C300, math::add, "8B442404F30F1002F30F104A04F30F105208F30F58"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C340, math::add_in_place, "F30F1001F30F104904F30F105108F30F58"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C370, math::scale,
                                             "F30F107C2404F30F1002F30F104A04F30F105208F30F59C7F30F59CFF30F59D7F30F11"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C3B0, math::cross, "8B442404F30F1002F30F104A04F30F105208F30F10"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C410, math::normalize,
                                             "F30F1002F30F104A04F30F105208F30F10E0F30F59C0F30F10E9F30F59C9F30F10F2F30F"
                                             "59D2F30F58C1F30F58C2F30F52"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C460, math::normalize_and_length,
                                             "F30F1002F30F104A04F30F105208F30F10E0F30F59C0F30F10E9F30F59C9F30F10F2F30F"
                                             "59D2F30F58C1F30F58C2F30F51"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C4C0, math::subtract, "8B442404F30F1002F30F104A04F30F105208F30F5C"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C500, math::subtract_in_place,
                                             "F30F1001F30F104904F30F105108F30F5C02F30F5C4A04F30F5C5208F30F11"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C530, math::distance,
                                             "F30F1001F30F104904F30F105108F30F5C02F30F5C4A04F30F5C5208F30F59C0F30F59C9"
                                             "F30F59D2F30F58C1F30F58C2F30F51"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C580, math::distance_squared,
                                             "F30F1001F30F104904F30F105108F30F5C02F30F5C4A04F30F5C5208F30F59C0F30F59C9"
                                             "F30F59D2F30F58C1F30F58C2F30F11"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C5C0, math::normalize_to, "F30F1002F30F104A04F30F105208F30F105C"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C6B0, math::length,
                                             "F30F1001F30F104904F30F105108F30F59C0F30F59C9F30F59D2F30F58C1F30F58C2F30F"
                                             "51"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C6F0, math::length_squared,
                                             "F30F1001F30F104904F30F105108F30F59C0F30F59C9F30F59D2F30F58C1F30F58C2F30F"
                                             "11"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C730, math::add_scaled_in_place,
                                             "F30F107C2404F30F1002F30F104A04F30F105208F30F59C7F30F59CFF30F59D7F30F58"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C800, math::dot, "D901D80AD941"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C8B0, math::lerp, "8B442404F30F107C"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014CB60, math::horizontal_distance,
                                             "F30F1001F30F104908F30F5C02F30F5C4A08F30F59C0F30F59C9F30F58C1F30F51"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014CBA0, math::horizontal_distance_squared,
                                             "F30F1001F30F104908F30F5C02F30F5C4A08F30F59C0F30F59C9F30F58C1F30F11"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014CCF0, math::rotate_y, "8B442404D1F8"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014CD50, math::negate, "538B028B5A04"),
                       footprints::vector3_at_ecx),
        // The math library's scalars and conversions (game/src/math/scalar.cpp, spec M10 §4): no pointers, so no
        // footprints.
        JSRF_REPLACE(0x0014C690, math::round_float, "F30F2D442404"),
        JSRF_REPLACE(0x0014C6A0, math::truncate_float, "F30F2C442404"),
        JSRF_REPLACE(0x0014C7F0, math::absolute, "D9442404D9E1"),
        JSRF_REPLACE(0x0014C820, math::square_root, "F30F51442404"),
        JSRF_REPLACE_FASTCALL(0x0014C840, math::max_int, "8BC23BCA0F4F"),
        JSRF_REPLACE(0x0014C850, math::max_float, "D9442404D9442408D8D133C0DFE0F6C401DB"),
        JSRF_REPLACE(0x0014C870, math::min_float, "D9442404D9442408D8D133C0DFE0F6C401DA"),
        JSRF_REPLACE(0x0014C890, math::lerp_scalar, "D9442408D864"),
        JSRF_REPLACE_FASTCALL(0x0014CBD0, math::lerp_color, "5356578BC18B"),
        JSRF_REPLACE_FASTCALL(0x0014CC60, math::clamp_int, "8B4424043BC10F4F"),
        JSRF_REPLACE_FASTCALL(0x0014CC80, math::clamp_uint, "8B4424043BC10F47"),
        JSRF_REPLACE(0x0014CCA0, math::clamp_float, "F30F10442404F30F5F"),
        JSRF_REPLACE(0x0014CCD0, math::scale_to_int, "F30F10442404F30F59"),
        JSRF_REPLACE(0x0014CD80, math::hypotenuse, "F30F10442404F30F10"),
        // The math library's angles (game/src/math/angle.cpp, spec M10 §4); restore_angle_table and MMATRIX's
        // restore_stack differ only at their 11th byte.
        JSRF_REPLACE_FASTCALL(0x0014C620, math::sin_of, "A1A44B260081E1FFFF0000C1F904D904"),
        JSRF_REPLACE_FASTCALL(0x0014C640, math::cos_of, "A1A44B260081E1FFFF0000C1F904D944"),
        JSRF_REPLACE_FASTCALL(0x0014C660, math::tan_of, "A1A44B260081E1FFFF0000C1F904F3"),
        JSRF_REPLACE(0x0014C770, math::asin_to_angle, "D9442404D9E8D9C1DCC8DEE9D9FAD9F3"),
        JSRF_REPLACE(0x0014C7A0, math::acos_to_angle, "D9442404D9E8D9C1DCC8DEE9D9FAD9C9"),
        JSRF_REPLACE(0x0014C7D0, math::atan2_angle, "D9442404D9442408D9"),
        JSRF_REPLACE(0x0014CAF0, math::save_angle_table, "A1A44B26008B"),
        with_footprint(JSRF_REPLACE_STDCALL(0x0014CB20, math::restore_angle_table, "8B44240466837802007527"),
                       footprints::nothing),
        // The math library's planes, triangles, segments and spheres (game/src/math/geometry.cpp, spec M10 §4).
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014B7A0, math::spheres_touch, "8B442404F30F1002F30F5C"),
                       footprints::float_at_ecx_if_set),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014B800, math::between_ends, "F30F1001F30F104904F30F105108F30F10"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014B860, math::closest_on_line, "8B442404F30F1000"),
                       footprints::vector3_at_ecx_if_set),
        with_footprint(JSRF_REPLACE(0x0014B910, math::make_segment,
                                    "8B4424088B4C240C8B542404F30F1000F30F104804F30F105008F30F1021F30F106904F30F107108"
                                    "F30F1102F30F114A04F30F115208F30F11"),
                       footprints::segment_at_first_argument),
        with_footprint(JSRF_REPLACE(0x0014C1C0, math::make_ray,
                                    "8B4424088B4C240C8B542404F30F1000F30F104804F30F105008F30F1021F30F106904F30F107108"
                                    "F30F1102F30F114A04F30F115208F30F5C"),
                       footprints::ray_at_first_argument),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014B9B0, math::inside_yz, "F30F104104F3"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014BAB0, math::inside_zx, "F30F104108F3"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014BBB0, math::inside_xy, "F30F1001F30F1049048B"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014BCB0, math::point_in_triangle, "F30F101D7CE5"),
                       footprints::nothing),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014BD00, math::distance_to_plane,
                                             "8B442404F30F104010F30F104814F30F105018F30F1058"),
                       footprints::vector3_at_ecx_if_set),
        with_footprint(JSRF_REPLACE(0x0014BD80, math::make_triangle, "8B4424088B54"),
                       footprints::triangle_at_first_argument),
        with_footprint(JSRF_REPLACE(0x0014BE70, math::make_triangle_with_vertices, "8B5424048B44"),
                       footprints::triangle_and_vertices_at_first_argument),
        with_footprint(JSRF_REPLACE(0x0014BE90, math::closest_points, "8B44240C8B4C"),
                       footprints::two_vector3s_if_set),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C100, math::line_meets_plane,
                                             "8B442404F30F104010F30F104814F30F105018F30F10E0"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C250, math::planes_facing, "F30F104110F3"),
                       footprints::nothing),
        // MMATRIX's look-at, inverse and Euler angles (game/src/matrix/derived.cpp, spec M10 §4).
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAF70, matrix::look_at, "A1044C26008B00F30F1040"),
                       footprints::current_and_rotation_matrix),
        with_footprint(JSRF_REPLACE(0x001BB460, matrix::invert, "A1044C26008B000F57"), footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB9C0, matrix::matrix_angles, "51A1044C2600"),
                       footprints::three_dwords_at_first_argument),

        // XAPILIB's heap (game/src/xapi/, spec M11 §4), stdcall like all of its functions. GetProcessHeap's bytes are
        // its whole body.
        JSRF_REPLACE_STDCALL(0x00148E3A, xapi::block_size, "8B4C240C8A41"),
        JSRF_REPLACE_STDCALL(0x00148991, xapi::extra_stuff, "8B442404F640"),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148897, xapi::insert_free_block, "558BEC51518B"), kFreeLists),
        // take_uncommitted_range, initialize_heap_segment and grow_block_in_place share their first 6 bytes (a frame of
        // 0xC bytes); the 7th tells them apart.
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148261, xapi::take_uncommitted_range, "558BEC83EC0C53"), kKernelCalls),
        with_footprint(JSRF_REPLACE_STDCALL(0x00148381, xapi::return_uncommitted_range, "8B4C24048B41"),
                       footprints::uncommitted_range_returned),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001485C0, xapi::destroy_heap_segment, "558BEC518B45"), kKernelCalls),
        JSRF_REPLACE(0x0014A838, xapi::process_heap, "A1D4DC2700C3"),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001483A2, xapi::insert_uncommitted_pages, "558BEC53568B"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001485F2, xapi::coalesce_free_blocks, "558BEC538B5D"), kFreeLists),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148435, xapi::find_and_commit_pages, "558BEC515183"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148E69, xapi::initialize_heap_segment, "558BEC83EC0C8B45"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014910E, xapi::decommit_free_block, "558BEC83EC24"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148A3C, xapi::grow_block_in_place, "558BEC83EC0C8B55"), kKernelCalls),
        // The entry points. RtlCreateHeap runs once, from XapiInitProcess at the XBE's entry, after the host has patched
        // the rows.
        lockstep_only(JSRF_REPLACE_STDCALL(0x00148F87, xapi::extend_heap, "558BEC83EC10"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001493B8, xapi::create_heap, "6A6868D80B1E"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001489AD, xapi::destroy_heap, "558BEC51578B"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001497DC, xapi::allocate, "687801000068"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00149F5E, xapi::free_block, "6A5068F80B1E"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A12E, xapi::reallocate, "682001000068"), kKernelCalls),
        // XAPI's wrappers over the heap.
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A821, xapi::heap_free, "FF74240CFF74"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A83E, xapi::local_alloc, "8B442404FF74"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A85B, xapi::local_free, "FF7424046A00"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x0014A805, xapi::heap_destroy, "FF742404E89F"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00145A2F, xapi::virtual_alloc, "558BECFF7514"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x00145A5D, xapi::virtual_free, "558BECF64511"), kKernelCalls),
        // The CRT's heap front end (game/src/crt/, spec M11 §4), cdecl. The game reaches malloc and free through the
        // jump thunks 0x0004A8F0 and 0x0004A900, which stay.
        lockstep_only(JSRF_REPLACE(0x0017C900, crt::heap_alloc, "8B44240485C0"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0017C927, crt::nh_malloc, "837C2404E077"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0017C953, crt::malloc, "FF3504522600"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0017C965, crt::free, "6A0C6858421E"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0017E64C, crt::realloc, "6A106830431E"), kKernelCalls),
        // _msize only reads (GetProcessHeap, then RtlSizeHeap, which takes no lock), so A/B can compare it.
        JSRF_REPLACE(0x0017E807, crt::msize, "6A106840431E"),
        lockstep_only(JSRF_REPLACE(0x00180D39, crt::calloc_crt, "568B7424080F"), kKernelCalls),
        // The angle table and MMATRIX's stack, which live in memory from VirtualAlloc (spec M11 §4 item 10). Each
        // runs once when the game starts or ends. create_angle_table's bytes hold its CALL to 0x0014C910.
        lockstep_only(JSRF_REPLACE(0x0014C910, math::build_angle_table, "83EC10576A04"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0014CAA0, math::create_angle_table, "E86BFEFFFF85"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0014CAD0, math::free_angle_table, "A1A44B260068"), kKernelCalls),
        lockstep_only(JSRF_REPLACE_STDCALL(0x001BB690, matrix::create_stack, "55568B74240C"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x001BB720, matrix::destroy_stack, "A10C4C260056"), kKernelCalls),
    };
    return table;
}

const Replacement* find_replacement(const char* name) {
    for (const Replacement& r : replacements()) {
        if (std::strcmp(r.name, name) == 0) return &r;
    }
    return nullptr;
}

}  // namespace game
