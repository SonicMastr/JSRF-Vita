// An object like the one before, played again from one record (spec M73): for the game's loops that draw many objects
// of one model. C declarations only, so that the game's units (which include no port C++) can call them.
//
// One object of a run is kept: its calls are made as always between jet2_calls_keep_begin() and jet2_calls_keep_end(),
// and the device thread copies their records. For each later object that would make the same calls with other world
// matrices, jet2_calls_repeat() writes one record with the matrices, and the device thread plays the kept records again
// with them. The caller knows that the objects are the same otherwise: the same model and material values, the same
// meshes seen, nothing else drawn and no state written between them (game/pickup_repeat.h).
// The third of a run is the first to keep: the first starts from whatever was before the run, and the second's records
// may still say a word that the first wrote after its last draw.
//
// Thread mode only; inline and check mode make every call at once, and every function here answers so.
#pragma once

#include <stdint.h>

#define JET2_REPEAT_OK 0
#define JET2_REPEAT_CALLS 1     // not now: not thread mode, a wait or a buffer change, something recorded since, or too
                                // much for the ring or for the device's copy
#define JET2_REPEAT_RECORDS 2   // the object's records are not of kinds that can be played again, or its world
                                // matrices are not the ones given
#define JET2_REPEAT_PATTERN 3   // of the new matrices, others would be left out than of the kept object's

#define JET2_REPEAT_MATRICES 16   // the most world matrices of one object

#ifdef __cplusplus
extern "C" {
#endif

// Whether objects can be repeated at all: thread mode, on the game thread.
int jet2_calls_repeat_ready(void);

// The object whose calls follow is kept (`compare` 0), or made in full to be compared with the kept one (1).
void jet2_calls_keep_begin(int compare);

// After the object's calls. `world` holds `count` matrices of 16 floats, one of each mesh drawn, in order: the matrix
// its parts were drawn at. JET2_REPEAT_OK when the object is kept (compare 0) or was compared (1).
int jet2_calls_keep_end(const float* world, uint32_t count, int compare);

// Plays the kept object again with these matrices, one of each mesh, leaving the game thread's copies as the object's own
// calls would. Anything but JET2_REPEAT_OK: nothing was done, and the caller makes the calls.
int jet2_calls_repeat(const float* world, uint32_t count);

// What jet2_calls_repeat() would answer, doing nothing (the check mode, which then makes the calls in full).
int jet2_calls_repeat_would(const float* world, uint32_t count);

// The objects that compared unlike the kept one, since start(); counted by the device thread.
uint32_t jet2_calls_repeat_differing(void);

#ifdef __cplusplus
}
#endif
