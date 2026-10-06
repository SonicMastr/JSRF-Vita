#pragma once
// A/B footprints (spec M9-D7, M12-D6) of the text area's second batch (game/src/text/: printing, the checkpoints' and
// the light's task methods) and of the progress object's set_status_bit: the memory outside the game globals a call
// writes, from its registers, its stack and the guest memory before the original runs. The first batch's text
// footprints are in footprints.h.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// 0x0003CE10, 0x0003CF20, 0x0003D170 (ECX: the printer): its current layer's glyph lists (+0x48 + layer * 0x25850)
// and the per-layer settings from +0x4B0F0 to +0x4B130 (depth, colour, scale, pen, line start, alpha: print sets them,
// the text moves the pen and `$c` sets the colour). The layer (+0x4B130) itself is not written.
void printer_layer(const FootprintCall& call, Footprint& out);
// 0x0003D5D0: the same on the game's printer (task 0x1166 in the task table); nothing without it.
void game_printer_layer(const FootprintCall& call, Footprint& out);
// 0x0003BBA0 (ECX: the checkpoints): the entries (count * 0x5C bytes), and, when the entry at the cursor is waiting or
// current, what adding its collision entry (+0x38) to the world writes (collision_entry_added).
void checkpoints_updated(const FootprintCall& call, Footprint& out);
// 0x0003BC80 (ECX: the checkpoints): the entries.
void checkpoint_entries(const FootprintCall& call, Footprint& out);
// 0x0003E5F0 (ECX: the light; stack: parent, id, flags): the root class's constructor's (task_constructed) and the
// light's 0x68 bytes.
void light_constructed(const FootprintCall& call, Footprint& out);
// 0x00039CB0 (ECX: the progress object; stack: the bit): the object, and for a bit below 32 the task manager's game
// value 0x151 + bit (+0x7868 + index * 4 of the manager at *(0x0022FCE0)).
void status_bit_set(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
