#pragma once
// A/B footprints of the MMATRIX rows (spec M9-D7, §4): the memory outside the game globals that a call writes. The
// matrix stack's block is on the game's heap, so the current matrix, the next slot and the caller's output buffers are
// all outside the globals; the stack's cells and globals (0x00264xxx) are inside them. Each footprint reads the stack
// as it is before the original runs.
#include "game/hybrid/replacements.h"

namespace game::matrix_footprints {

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
// Nothing outside the globals: a function that only reads through its pointer.
void nothing(const FootprintCall& call, Footprint& out);

}  // namespace game::matrix_footprints
