// The port's side of the collision walks (game/collision_far.h, M40, and game/triangle_boxes.h, M78): the clock and log
// of their line, and the boxes' switch. The game's units ask through plain functions, because they are compiled with
// the game's packing.
#include <psp2/kernel/processmgr.h>

#include "ab_switch.h"

extern "C" void HostLogLine(const char * line);   // Jet2's host/log.cpp

extern "C" unsigned long long jet2_far_now_us(void) { return sceKernelGetProcessTimeWide(); }
extern "C" void jet2_far_line(const char * line) { HostLogLine(line); }

static jet2::ab::Switch triangle_boxes("JET2_TRIANGLE_BOXES");
extern "C" int jet2_triangle_boxes_on(void) { return triangle_boxes.on(); }
