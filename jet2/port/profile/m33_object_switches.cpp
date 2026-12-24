// The speed switches of the game thread's particle, pickup and stage object walks (game/object_walks.h). The game's
// units ask through plain functions, because they are compiled with the game's packing.
#include "ab_switch.h"

namespace {
jet2::ab::Switch s_pickups("JET2_M33_PICKUPS");       // the pickups' walks ask ahead; phase 1 skips the others' matrices
jet2::ab::Switch s_particles("JET2_M33_PARTICLES");   // the particles' walks ask ahead
jet2::ab::Switch s_objects("JET2_M33_OBJECTS");       // the stage objects' and rails' walks ask ahead
}

extern "C" int jet2_m33_pickups_on(void) { return s_pickups.on(); }
extern "C" int jet2_m33_particles_on(void) { return s_particles.on(); }
extern "C" int jet2_m33_objects_on(void) { return s_objects.on(); }
