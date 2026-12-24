// The speed switches of the edits of game/stage_patches.py (spec M33), asked from the game's code, which includes none of
// the port's C++ headers.
#include "../profile/ab_switch.h"

namespace {
// DrawMesh3 asks a part's material for the one word it reads (JET2_M33_MATERIAL).
jet2::ab::Switch material_alone("JET2_M33_MATERIAL");
}  // namespace

extern "C" int jet2_material_alone(void) { return material_alone.on(); }
