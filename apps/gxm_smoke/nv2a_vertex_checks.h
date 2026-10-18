#pragma once
#include "smoke_renderer.h"
// NV2A vertex programs on the product renderer (spec M17-D15.3, second item): strict and bounded lowerings of hand-encoded
// microcode, each pixel exact against xshader::run and against the hand-worked bytes of its case (the RCC signed zeros,
// the zero-product rule with -0 factors, infinities and NaNs, relative-address reads in and out of c[-96..95], and the
// left-to-right DP4 sum).
bool nv2a_vertex_checks(SmokeRenderer&, unsigned& frames, std::string&);
