// The switch of the boxes kept for a stage's regions (game/region_boxes.h, M79). The game's units ask through a plain
// function, because they are compiled with the game's packing.
#include "ab_switch.h"

static jet2::ab::Switch region_boxes("JET2_REGION_BOXES");
extern "C" int jet2_region_boxes_on(void) { return region_boxes.on(); }
