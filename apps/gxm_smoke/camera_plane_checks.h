#pragma once
#include "smoke_renderer.h"
// Geometry that crosses the camera plane (spec M17-D4, amended 2026-10-18): a floor that runs from in front of the
// camera to behind it, as the game's ground and walls do when the camera is low, drawn by an NV2A program (window
// coordinates and a negative w through the window-to-clip tail), by a pre-transformed draw (clip coordinates) and by a
// fixed-function draw (a perspective matrix), with culling off, culling the back faces and culling the front faces,
// into the back buffer and into a colour target. Two floors: one whose long edges run straight away from the camera
// (they meet at the screen centre) and one turned 30 degrees about the vertical.
//
// The reference is the floor clipped in homogeneous space (what the NV2A and every PC renderer draw). libgxm divides by
// w before it culls (GPU User's Guide, MTE), so with its W clamp off a vertex behind the camera lands mirrored and the
// floor is culled or drawn above the horizon; with the clamp on (its 1e-5 default) such a vertex is pushed far out
// along its own direction instead. That placement and the clipped floor agree where an edge runs straight away from
// the camera; for the turned floor they differ in a thin wedge along each long edge. Every pixel outside those wedges
// (with a margin of two pixels from every edge) must match; the pixels inside are counted and logged, as the
// measurement of which placement the GPU follows.
bool camera_plane_checks(SmokeRenderer&, unsigned& frames, std::string&);
