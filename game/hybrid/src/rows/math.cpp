// game::replacements()'s rows for one area (spec M12-D9):
// the math library (game/src/math/, spec M10 §4) and its angle table (spec M11 §4).
#include "rows/rows.h"

#include "footprints.h"
#include "math/math.h"

namespace game::rows {

std::vector<Replacement> math() {
    return {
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
        with_footprint(JSRF_REPLACE(0x0014BD80, math::make_triangle, "8B4424088B54240C"),
                       footprints::triangle_at_first_argument),
        with_footprint(JSRF_REPLACE(0x0014BE70, math::make_triangle_with_vertices, "8B5424048B44240C8B"),
                       footprints::triangle_and_vertices_at_first_argument),
        with_footprint(JSRF_REPLACE(0x0014BE90, math::closest_points, "8B44240C8B4C"),
                       footprints::two_vector3s_if_set),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C100, math::line_meets_plane,
                                             "8B442404F30F104010F30F104814F30F105018F30F10E0"),
                       footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x0014C250, math::planes_facing, "F30F104110F3"),
                       footprints::nothing),
        // The angle table, which lives in memory from VirtualAlloc (spec M11 §4 item 10). Each runs once, when the game
        // starts or ends. create_angle_table's bytes hold its CALL to 0x0014C910.
        lockstep_only(JSRF_REPLACE(0x0014C910, math::build_angle_table, "83EC10576A04"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0014CAA0, math::create_angle_table, "E86BFEFFFF85"), kKernelCalls),
        lockstep_only(JSRF_REPLACE(0x0014CAD0, math::free_angle_table, "A1A44B260068"), kKernelCalls),
    };
}

}  // namespace game::rows
