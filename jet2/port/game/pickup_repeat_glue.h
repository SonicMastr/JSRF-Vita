// jet2/port/game: M73, what the pickups' draw (pickup_repeat_game.h, in a unit of the game) asks of the port
// (pickup_repeat_vita.cpp). Game units include no header of the port's C++, so this is C.
#pragma once

#include <stdint.h>

#define JET2_PICKUP_MESHES 8   // the most meshes of an object that is played again, each outline counted as one

// One pickup about to be drawn: what decides which calls it makes, and the matrices that differ from one to the next.
struct Jet2PickupObject {
    const void* model;
    const void* motion;
    uint32_t light;    // the bits of the model's stage1AlphaOffset: the environment map's texture matrix has it
    uint32_t meshes;   // the meshes and outlines it draws; above JET2_PICKUP_MESHES: more than are kept, the rest not said
    const void* mesh[JET2_PICKUP_MESHES];   // the mesh, or the outline's buffer entry
    float world[JET2_PICKUP_MESHES][16] __attribute__((aligned(16)));   // the matrix each is drawn at, in order
};

// What a draw adds to the game's counters.
struct Jet2PickupCounts {
    uint32_t triangles, draws, objects;
};

// What to do with an object.
#define JET2_PICKUP_DRAW 0       // the game's draw
#define JET2_PICKUP_KEEP 1       // the game's draw, then jet2_pickup_drawn()
#define JET2_PICKUP_COMPARE 2    // the same, to be compared with the kept one (JET2_M73_CHECK=1)
#define JET2_PICKUP_REPEATED 3   // done: it was played again; add the counts to the game's

#ifdef __cplusplus
extern "C" {
#endif

// A list of pickups begins, also one that goes the game's way: no run carries over. Returns whether this list's pickups go
// this way (the switch JET2_M73_REPEAT, or the count lines). The answer holds for the whole list: JET2_AB turns the switch
// over on the device thread, in the middle of a list too, and a run counted from there would keep a pickup whose records
// lean on state that another model set.
int jet2_pickup_list_begin(void);
// A pickup drawn by another way (a model this does not take): the run ends.
void jet2_pickup_other(void);
// Before an object's draw.
int jet2_pickup_plan(const struct Jet2PickupObject* object, struct Jet2PickupCounts* repeated);
// After the draw of a JET2_PICKUP_KEEP or JET2_PICKUP_COMPARE object, with what it added to the counters.
void jet2_pickup_drawn(int plan, const struct Jet2PickupObject* object, const struct Jet2PickupCounts* made);

#ifdef __cplusplus
}
#endif
