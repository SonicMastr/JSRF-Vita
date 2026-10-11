#pragma once
#include "raster_state.h"
#include <psp2/gxm.h>
namespace rhi::gxm {
void set_raster(SceGxmContext*, const RasterState&);
void set_viewport(SceGxmContext*, const Viewport&);
} // namespace rhi::gxm
