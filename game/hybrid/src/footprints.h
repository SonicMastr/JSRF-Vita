#pragma once
// A/B footprints of the game-function rows (spec M9-D7): the memory outside the game globals that a call writes, from
// the call's registers and the state before the original runs. MMATRIX's matrix stack is on the game's heap, so the
// current matrix, the next slot and the caller's output buffers are outside the globals; the stack's cells and the
// math library's result dwords (0x00264xxx) are inside them.
#include <cstdint>
#include <utility>
#include <vector>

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
// The graffiti-spot registry (game/src/graffiti/, footprints_graffiti.cpp). A spot is found by its key (the first stack
// argument) in the registry at ECX, as the original finds it; a missing key names nothing for the spot.
// queue_query: the registry, the old last link (the head or the last query's next field) and the query's +0xC-+0x1B.
void query_queued(const FootprintCall& call, Footprint& out);
void spot_active_by_key(const FootprintCall& call, Footprint& out);     // the spot's active flag (+0xA0)
void spot_position_by_key(const FootprintCall& call, Footprint& out);   // the spot's position (+0xD4, 12 bytes)
// track_current_object: the task's table and count (+0x94-+0x187), and a new entry's slots past them when its spot has
// more than fit.
void spot_task_tracked(const FootprintCall& call, Footprint& out);
// answer_queries (0x0003E9C0): each queued query's found_key and found (+0xC, 8 bytes), or one span past the regions a
// footprint holds.
void queries_answered(const FootprintCall& call, Footprint& out);
// place_spot (0x0003EA80; the spot is the first stack argument) and place_spot_by_key (0x0003F3D0; found by its key):
// the spot's bounds, its slots, its parts, and for a matrix part the matrix stack's next slot and cell.
void spot_placed(const FootprintCall& call, Footprint& out);
void spot_placed_by_key(const FootprintCall& call, Footprint& out);
// set_group_value (0x0003EDA0; the group at ECX) and set_group_value_by_id (0x0003EDF0; the group is task `id`, the
// first stack argument): the group_value (+0x60) of each kind-0 member's task the game's manager finds.
void group_value_set(const FootprintCall& call, Footprint& out);
void group_value_set_by_id(const FootprintCall& call, Footprint& out);

// The media loader's batch (game/src/media/). update_probes (0x00039A80) writes each probe's inside flag and settings
// (+0x0C, 0x38 bytes) in the zone list at ECX: one region per probe, or, past the regions a footprint holds, one region
// from the first probe's to the end of the last's, which only adds memory the call leaves alone.
void probes_of_zone_list_at_ecx(const FootprintCall& call, Footprint& out);
// relocate_parts (0x0006EA40): the header's parts offset and the parts it names (the header is the first stack
// argument; its count byte at +1 and offset at +4 are read before the call relocates them).
void part_table_at_first_argument(const FootprintCall& call, Footprint& out);
// 0x00144F60: up to 32 PCM words per channel per positive block pair,
// and each channel's two history words. Marker stops may leave these unchanged.
void nibble_decoder_outputs(const FootprintCall& call, Footprint& out);

// The text area (game/src/text/, spec M12): the printer's current layer (read from ECX + 0x4B130 before the call), the
// checkpoints' cursor, and the light's matrix slot and scene vectors.
void text_colour(const FootprintCall& call, Footprint& out);           // ECX + 0x4B0F8 + layer * 4: the layer's colour
void text_layer_lists(const FootprintCall& call, Footprint& out);      // ECX + 0x48 + layer * 0x25850: its glyph lists
void checkpoint_at_cursor(const FootprintCall& call, Footprint& out);  // ECX + 0x44, and the 0x5C-byte entry at it
// The same for the game's checkpoints (task 0x19B5 in the task table), and layer 0's scale of the game's printer (task
// 0x1166), which measure sets and puts back: nothing when the task does not exist.
void game_checkpoint_at_cursor(const FootprintCall& call, Footprint& out);
void game_printer_scale(const FootprintCall& call, Footprint& out);
// The slot after the current matrix and the current cell (as next_matrix), and the two vectors at +0x578 and +0x588
// of the scene object whose address is at 0x00251D7C.
void light_vectors(const FootprintCall& call, Footprint& out);

// Templates for the common shapes of game code (spec M12-D6), so a row needs no footprint of its own. A null pointer, or
// a stack argument the call does not have, names nothing: the original would not have written through it.
//
// The `Size` bytes at ECX: a method's object (`this`), or the part of it the method writes.
template <uint32_t Size>
void object_at_ecx(const FootprintCall& call, Footprint& out) {
    if (call.ecx != 0) out.add(call.ecx, Size);
}
// The `Size` bytes at ECX + `Offset`: the fields of `this` a method writes, when they lie in one run.
template <uint32_t Offset, uint32_t Size>
void bytes_at_ecx(const FootprintCall& call, Footprint& out) {
    if (call.ecx != 0) out.add(call.ecx + Offset, Size);
}
// The `Size` bytes at EDX + `Offset`: a fastcall's second parameter, a pointer the function writes through.
template <uint32_t Offset, uint32_t Size>
void bytes_at_edx(const FootprintCall& call, Footprint& out) {
    if (call.edx != 0) out.add(call.edx + Offset, Size);
}
// The `Size` bytes at stack argument `Index` (0 is the first stack argument; a thiscall's `this` is ECX, not one).
template <uint32_t Index, uint32_t Size>
void object_at_argument(const FootprintCall& call, Footprint& out) {
    if (Index < call.stack_count && call.stack[Index] != 0) out.add(call.stack[Index], Size);
}
// The `Size` bytes at stack argument `Index` + `Offset`.
template <uint32_t Index, uint32_t Offset, uint32_t Size>
void bytes_at_argument(const FootprintCall& call, Footprint& out) {
    if (Index < call.stack_count && call.stack[Index] != 0) out.add(call.stack[Index] + Offset, Size);
}

// `size` bytes at each of `addresses` in at most `regions` regions (at least 1), appended to `out`: the addresses in
// order, cut into runs at the `regions - 1` widest gaps between neighbours, each run one region from its first address
// to the end of its last. The memory between the addresses of a run is added too, which only adds memory the call leaves
// alone; cutting at the widest gaps keeps out the distance between two heaps, whose pages between may not be committed
// (A/B reads every byte of a region: a span from 0x05Dxxxxx to 0x07E4xxxx crossed decommitted arena pages).
void clustered_regions(std::vector<uint32_t> addresses, uint32_t size, uint32_t regions, Footprint& out);

// Adds `size` bytes at each address `each` names: one region each while they fit in the regions `out` has left, or else
// one region from the lowest to the end of the highest, which only adds memory the call leaves alone. `each` is called
// twice, as each(visit), and calls visit(address) for every address in the same order both times.
template <typename Each>
void each_or_span(Each each, uint32_t size, Footprint& out) {
    uint32_t count = 0;
    uint32_t low = 0xFFFFFFFF, high = 0;
    each([&](uint32_t a) {
        ++count;
        if (a < low) low = a;
        if (a > high) high = a;
    });
    if (count == 0) return;
    if (count <= Footprint::kMaxRegions - out.count) each([&](uint32_t a) { out.add(a, size); });
    else out.add(low, high - low + size);
}

// The same, but past the regions left, clustered_regions over them (an overflow when none are left): for addresses
// that may lie in different heaps, which one span could join across pages that are not committed.
template <typename Each>
void each_or_clusters(Each each, uint32_t size, Footprint& out) {
    std::vector<uint32_t> addresses;
    each([&](uint32_t a) { addresses.push_back(a); });
    if (addresses.empty()) return;
    const uint32_t left = Footprint::kMaxRegions - out.count;
    if (addresses.size() <= left) each([&](uint32_t a) { out.add(a, size); });
    else clustered_regions(std::move(addresses), size, left == 0 ? 1 : left, out);
}

}  // namespace game::footprints
