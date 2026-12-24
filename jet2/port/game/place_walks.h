// jet2/port/game: the walks over stage objects and pickups place and test an object with the matrix in registers
// (place_patches.py, engine/MatrixStack.cpp).
//
// Each object the walks draw takes a push, a translation, up to three turns, a scale and a store, one function each, and
// each step loads the rows that the one before has just stored; on a Cortex-A9 NEON waits for that. jet2_push_placed
// does the same steps on registers and writes once. The visibility tests that follow read a sphere that NEON has just
// written; the jet2_*_visible functions test it in registers and give the core one word.
//
// The stage set's walks and the falling objects' draw also ask the cache (walk_ahead.h) for lines of the object four
// places on, as the other walks over these arrays do (game_patches.py).
//
// Each has a switch (profile/m50_object_switches.cpp), read once a walk or a test. Both ways draw and compute the same.
#pragma once

#include "walk_ahead.h"

extern "C" {
int jet2_m50_place_on(void);
int jet2_m50_cull_on(void);
int jet2_m50_ask_on(void);
}

void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,
                      const int * third, const float * scale, float * store);
void jet2_billboard_bone(float * out, const float * v);
unsigned jet2_node_visible(const float * translation, const float * centre, float radius, int scaled);
unsigned jet2_transformed_visible(const float * sphere, float * z);
unsigned jet2_translated_visible(const float * translation, float radius, float * z);
