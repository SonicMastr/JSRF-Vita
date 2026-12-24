// The speed switch of the object walks' matrices (game/place_walks.h). The game's units ask
// through plain functions, because they are compiled with the game's packing.
#include "ab_switch.h"

namespace {
jet2::ab::Switch s_place("JET2_M50_PLACE");   // an object's matrix made in registers
}

extern "C" int jet2_m50_place_on(void) { return s_place.on(); }
