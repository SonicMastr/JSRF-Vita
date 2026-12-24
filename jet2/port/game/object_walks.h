// jet2/port/game: what the game thread's walks over particles, pickups and stage objects do faster (object_patches.py).
//
// In a full scene these walks spend most of their time waiting for memory: each step loads an object that is in neither
// cache, mostly to find that there is little or nothing to do with it. Two things help. A walk asks the cache (PLD) for
// the lines of an element some places ahead, so that several line fills are on the way at once; and a draw leaves out,
// before the matrix work, what the game's own test would leave out after it.
//
// Each has a switch (profile/m33_object_switches.cpp), read once a walk. Both ways draw and compute the same.
//
// The includer declares what jet2_pickup_in_view uses: D3DVECTOR4, TransformVertex, DrawScale and g_pMGameGLInterface.
#pragma once

#include "walk_ahead.h"

extern "C" {
int jet2_m33_pickups_on(void);
int jet2_m33_particles_on(void);
int jet2_m33_objects_on(void);
}

// Asks for the lines (offsets into the element, one ask each) of element `at` of an array of `count`, if it has one.
template <unsigned... Lines, class Element>
__attribute__((always_inline)) inline void jet2_ask_element(const Element * array, unsigned at, unsigned count) {
    if (at < count) jet2_ask<Lines...>(array + at);
}

// The same for the object that slot `at` of an array of pointers holds (a free slot holds null).
template <unsigned... Lines, class Element>
__attribute__((always_inline)) inline void jet2_ask_slot(Element * const * slots, int at, int count) {
    if (at < count) jet2_ask<Lines...>(slots[at]);
}

// The same for the object `at` places into an order of slot numbers (a system's particles, far to near).
template <unsigned... Lines, class Element>
__attribute__((always_inline)) inline void jet2_ask_sorted(Element * const * slots, const int * order, int at,
                                                           int count) {
    if (at < count) jet2_ask<Lines...>(slots[order[at]]);
}
