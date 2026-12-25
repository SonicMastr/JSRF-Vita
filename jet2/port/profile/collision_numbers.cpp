// The port's side of the collision walks' filter (game/collision_far.h, M40): the clock and log of its line. The game's
// units ask through plain functions, because they are compiled with the game's packing.
#include <psp2/kernel/processmgr.h>

extern "C" void HostLogLine(const char * line);   // Jet2's host/log.cpp

extern "C" unsigned long long jet2_far_now_us(void) { return sceKernelGetProcessTimeWide(); }
extern "C" void jet2_far_line(const char * line) { HostLogLine(line); }
