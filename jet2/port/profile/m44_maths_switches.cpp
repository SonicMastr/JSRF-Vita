// The speed switches of the game thread's small maths (game/maths_patches.py). The game's units ask
// through plain functions, because they are compiled with the game's packing.
#include "ab_switch.h"

namespace {
jet2::ab::Switch s_volume("JET2_M44_VOLUME");   // the six-plane volume test in one function
}

extern "C" int jet2_m44_volume_on(void) { return s_volume.on(); }
