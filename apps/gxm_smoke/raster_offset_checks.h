#pragma once
#include "smoke_renderer.h"
// Where a draw lands and where it samples, to a quarter pixel (spec M17-D15.3, fixed-function semantics and
// orientation): quads with edges at quarter-pixel window positions, and a 64x64 point-sampled texture of unique texels
// mapped one texel a pixel with a quarter-pixel offset, drawn by an NV2A program (window coordinates through the
// window-to-clip tail), by a pre-transformed draw (clip coordinates through a viewport at the origin) and by a
// fixed-function draw (through a viewport at the NV2A screen-space offset, 0.53125, as xd3d8 sets it). Every pixel is
// checked against GL's rules: a pixel is covered when its centre (i + 0.5, j + 0.5) is inside, and samples the texel
// under its centre. A renderer that rasterizes or samples half a pixel off fails here.
bool raster_offset_checks(SmokeRenderer&, unsigned& frames, std::string&);
