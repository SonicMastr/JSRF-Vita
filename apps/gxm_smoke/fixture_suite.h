#pragma once
// Every frame the GXM device fixtures submit, in the order the device app (main.cpp) submits them: the presentation,
// geometry-recycling, quadrant and streaming frames, then each check family (spec M17-D15.3). The device app runs the
// suite on the product's renderer; the key collector (collect_main.cpp) runs the same code on an observer backend, so
// the bank it builds holds exactly the programs these frames use. The suite is the one definition of both.
#include "smoke_renderer.h"

#include <string>

// Runs the suite. In Device mode a pixel that differs from its reference fails the run with `err`; in Collect mode
// (SmokeRenderer::compares() false) nothing is compared, and the run fails only if a frame is refused or a pixel read
// leaves the 640x480 image.
bool run_fixture_suite(SmokeRenderer& backend, std::string& err);
