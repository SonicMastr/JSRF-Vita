#pragma once
// A/B footprints of the game-function rows (spec M9-D7): the memory outside the game globals that a call writes, from
// the call's registers and the state before the original runs. MMATRIX's matrix stack is on the game's heap, so the
// current matrix, the next slot and the caller's output buffers are outside the globals; the stack's cells and the
// math library's result dwords (0x00264xxx) are inside them.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// The current matrix (64 bytes): every function that changes it in place.
void current_matrix(const FootprintCall& call, Footprint& out);
// The current matrix and the scratch matrix (the matrix at 0x00264C08), which the axis and quaternion rotations build
// their rotation in.
void current_and_scratch(const FootprintCall& call, Footprint& out);
// The slot after the current matrix (64 bytes) and the current cell: push and push_identity.
void next_matrix(const FootprintCall& call, Footprint& out);
// The current cell: pop.
void current_cell(const FootprintCall& call, Footprint& out);
// The matrix at ECX (64 bytes): store.
void matrix_at_ecx(const FootprintCall& call, Footprint& out);
// The three floats at ECX: get_translation.
void vector3_at_ecx(const FootprintCall& call, Footprint& out);
// The outputs of a point batch (ECX) of EDX points: from the first output to the end of the last.
void point_batch_outputs(const FootprintCall& call, Footprint& out);
// The math library (spec M10 §4): optional outputs (null means not written), and the structures the cdecl builders
// fill through their first stack argument.
void float_at_ecx_if_set(const FootprintCall& call, Footprint& out);
void vector3_at_ecx_if_set(const FootprintCall& call, Footprint& out);
void segment_at_first_argument(const FootprintCall& call, Footprint& out);   // start, direction and end: 0x2C bytes
void ray_at_first_argument(const FootprintCall& call, Footprint& out);       // start and direction: 0x1C bytes
void triangle_at_first_argument(const FootprintCall& call, Footprint& out);  // p0, d and normal: 0x1C bytes
void triangle_and_vertices_at_first_argument(const FootprintCall& call, Footprint& out);   // and the addresses: 0x28
void two_vector3s_if_set(const FootprintCall& call, Footprint& out);         // stack arguments 1 and 2
void three_dwords_at_first_argument(const FootprintCall& call, Footprint& out);   // matrix_angles' angles
// look_at: the current matrix and the matrix it builds its rotations in (the address at 0x0022E600).
void current_and_rotation_matrix(const FootprintCall& call, Footprint& out);
// Nothing outside the globals: a function that only reads through its pointer.
void nothing(const FootprintCall& call, Footprint& out);
// XAPILIB's heap (spec M11 §4): the record return_uncommitted_range clears (its link, address and size) and the heap's
// list head it becomes (Heap+0x4C), found through the segment (the first stack argument) as the original finds it.
void uncommitted_range_returned(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
