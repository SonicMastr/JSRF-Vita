// jet2/port/game: the walks over stage objects and pickups place an object with the matrix in registers
// (place_patches.py, engine/MatrixStack.cpp).
//
// Each object the walks draw takes a push, a translation, up to three turns, a scale and a store, one function each, and
// each step loads the rows that the one before has just stored; on a Cortex-A9 NEON waits for that. jet2_push_placed
// does the same steps on registers and writes once.
//
// It has a switch (profile/m50_object_switches.cpp), read once a place. Both ways draw and compute the same.
#pragma once

extern "C" {
int jet2_m50_place_on(void);
}

void jet2_push_placed(const float * translation, const float * lift, const int * first, const int * second,
                      const int * third, const float * scale, float * store);
void jet2_billboard_bone(float * out, const float * v);
