#pragma once
// A/B footprints (spec M9-D7, M12-D6) of the model area's rows (game/src/model/): the memory outside the game globals that
// a call writes, worked out from its registers, its stack and the guest memory before the original runs.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// 0x0005FE80 (ECX: the emitter): the matrix stack's next slot and the current cell (push, load), and the emitter's
// visible_ticks and alpha (+0x15C, +0x160).
void emitter_faded(const FootprintCall& call, Footprint& out);
// 0x00061F10 (ECX: the emitter): sorted_count (+0x90) and the first `capacity` entries of its two sort arrays.
void depths_filled(const FootprintCall& call, Footprint& out);
// 0x00060470 (ECX: the emitter; stack: descending, low, high): sort_keys and sort_values from low through high.
void depths_sorted(const FootprintCall& call, Footprint& out);
// The chain walks (ECX: the manager task; stack: the chain id, and for the direction the vector): each emitter of the chain
// as the original finds them, with the field the function writes. A chain longer than Footprint::kMaxRegions overflows the
// footprint, which stops an A/B run.
void chain_positions_set(const FootprintCall& call, Footprint& out);     // 0x000606C0: definition.position
void chain_directions_set(const FootprintCall& call, Footprint& out);    // 0x00060730: direction, and the vector normalised
void chain_blends_set(const FootprintCall& call, Footprint& out);        // 0x000609E0: blend_factor
void chain_keep_alives_set(const FootprintCall& call, Footprint& out);   // 0x00060930: age through keep_alive
// The cdecl wrappers (stack: the chain id, and the vector): the same, on the game's manager (task 0xE8).
void game_chain_positions_set(const FootprintCall& call, Footprint& out);    // 0x00060B10
void game_chain_directions_set(const FootprintCall& call, Footprint& out);   // 0x00060B40
void game_chain_cleared(const FootprintCall& call, Footprint& out);          // 0x00060B70: chain_cleared on the manager

// 0x0005FAF0 and 0x0005FC40 (ECX: the emitter; stack: the slot, the particle): the particle slot in the vertex buffer, 0x50
// bytes of quads or 0x90 of triangles.
void sprite_quad_written(const FootprintCall& call, Footprint& out);
void sprite_triangles_written(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
