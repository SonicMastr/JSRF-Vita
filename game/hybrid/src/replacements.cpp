// The table of game-function replacements (spec M7-D2). Add a row for every decompiled function that replaces its
// original; the host checks each row's bytes and patches a JMP over them (host/patch/game_replacements.cpp).
#include "game/hybrid/replacements.h"

#include <cstring>

#include "matrix/matrix.h"
#include "matrix_footprints.h"
#include "rng.h"

namespace game {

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
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BA8F0, matrix::load, "A1044C26008B000F18000F184020F7"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BA950, matrix::store, "0F18010F184120"),
                       matrix_footprints::matrix_at_ecx),
        JSRF_REPLACE(0x001BA9B0, matrix::current_matrix, "A1044C26008B00C3"),
        with_footprint(JSRF_REPLACE(0x001BA9C0, matrix::push, "8B15044C26008B028BC8"), matrix_footprints::next_matrix),
        with_footprint(JSRF_REPLACE(0x001BAA00, matrix::push_identity, "8B15044C26008B020F18"),
                       matrix_footprints::next_matrix),
        with_footprint(JSRF_REPLACE(0x001BAA50, matrix::pop, "A1044C26008B0883E940"), matrix_footprints::current_cell),
        with_footprint(JSRF_REPLACE(0x001BB3D0, matrix::reset_rotation,
                                    "A1044C26008B000F18000F184020B900000000BA0000803F891089480489480889480C894810"
                                    "89501489481889481C89482089482489502889482CC3"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB410, matrix::get_translation, "A1044C26008B00D94030"),
                       matrix_footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB430, matrix::set_translation, "A1044C26008B0085C97412"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB5E0, matrix::transpose, "A1044C26008B008B4804"),
                       matrix_footprints::current_matrix),
        JSRF_REPLACE(0x001BB750, matrix::save_stack, "A1044C26008B0D084C2600"),
        with_footprint(JSRF_REPLACE_STDCALL(0x001BB780, matrix::restore_stack, "8B4424046683780200"),
                       matrix_footprints::nothing),
        with_footprint(JSRF_REPLACE(0x001BAA60, matrix::translate, "A1044C26008B00F30F10442404F3"),
                       matrix_footprints::current_matrix),
        // translate_by, translate_back_by and scale_by load their vector the same way and first differ at their 46th
        // byte (ADDPS, MOVAPS to a scratch register, or MOVAPS to row 0).
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAAA0, matrix::translate_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F58"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAAE0, matrix::translate_back_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F28"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB630, matrix::translate_x, "A1044C26008B00F30F104424040FC6C0000F5900"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB650, matrix::translate_y, "A1044C26008B00F30F104424040FC6C0000F594010"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB670, matrix::translate_z, "A1044C26008B00F30F104424040FC6C0000F594020"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB230, matrix::scale, "A1044C2600F30F10442404F3"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB270, matrix::scale_by,
                                             "A1044C26008B00F30F1001F30F104904F30F1051080FC6C0000FC6C9000FC6D2000F5900"
                                             "0F5948100F5950200F29"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB2B0, matrix::scale_uniform, "A1044C2600F30F104424040F"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB960, matrix::scale_x, "A1044C2600F30F104424048B000FC6C0000F5900"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB980, matrix::scale_y, "A1044C2600F30F104424048B000FC6C0000F594010"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE(0x001BB9A0, matrix::scale_z, "A1044C2600F30F104424048B000FC6C0000F594020"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAB20, matrix::transform_point, "A1044C26008B0085D2"),
                       matrix_footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC00, matrix::transform_vector, "A1044C26008B00F30F1002"),
                       matrix_footprints::vector3_at_ecx),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BABA0, matrix::transform_points, "5356578B018B"),
                       matrix_footprints::point_batch_outputs),
        // rotate_y and rotate_z differ only at their 55th byte (which row the sine multiplies).
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB2E0, matrix::rotate_x, "85C9744AA104"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB330, matrix::rotate_y,
                                             "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
                                             "C6C0000FC6C9000F28D00F28D90F59000F594820"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB380, matrix::rotate_z,
                                             "85C97447A1044C2600D1F981E1F87F0000030DA44B2600F30F104104F30F10098B000F"
                                             "C6C0000FC6C9000F28D00F28D90F59000F594810"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC50, matrix::rotate_xyz, "8B018B51048B"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAC70, matrix::rotate_axis, "8BC18B15B0E5"),
                       matrix_footprints::current_and_scratch),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BB7C0, matrix::rotate_quaternion, "8B15044C26008BC1"),
                       matrix_footprints::current_and_scratch),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BADB0, matrix::multiply_left, "A1044C26008B000F28"),
                       matrix_footprints::current_matrix),
        with_footprint(JSRF_REPLACE_FASTCALL(0x001BAE90, matrix::multiply_right, "A1044C26008B000F10"),
                       matrix_footprints::current_matrix),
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
