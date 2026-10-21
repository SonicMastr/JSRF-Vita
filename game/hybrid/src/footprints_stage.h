#pragma once
// A/B footprints (spec M9-D7, M12-D6) of the stage area's rows (game/src/stage/): the memory outside the game globals
// that a call writes, worked out from its registers, its stack and the guest memory before the original runs.
#include "game/hybrid/replacements.h"

namespace game::footprints {

// 0x0006A8D0 (ECX: the stage's drawing object; stack: the shift): the object's pending list head and last link and its
// 256 buckets (+0x24-+0x82B, one region), and the `next` (+0xC) of each node on the pending list: one region each
// while they fit in the regions left, or runs of them cut at the widest gaps (each_or_clusters: the nodes lie in more
// than one heap). A list of more than 0x10000 nodes overflows the footprint.
void pending_sorted(const FootprintCall& call, Footprint& out);

// 0x00066D80 (ECX: the ground world): each probe's hit, normal, mode, index, distance and laps (+0x30-+0x4F).
void probes_updated(const FootprintCall& call, Footprint& out);
// 0x000676A0 (ECX: the animation host): the 0x30 bytes of the header record at *(this+0x33C).
void anim_header_reset(const FootprintCall& call, Footprint& out);
// 0x00067730 (ECX: the animation host): groups[1], header+0x14 records of 0x20 bytes.
void anim_group_filled(const FootprintCall& call, Footprint& out);

}  // namespace game::footprints
