// What the census lines (draw_census.h) say of a texture whose texels have been scanned. The render thread writes the
// census, and may not read what the device thread writes into a texture once a scan is published (objects.h), so the
// device thread records these after the publication, and only while the census is wanted.
#pragma once

#include <cstdint>

#include "region.h"

namespace jet2::gxm {

struct TextureFacts {
    uint8_t min_alpha = 0;
    uint8_t has_grid = 0;
    // texels of alpha 0 and all texels, of the first level and of the others (TextureScan)
    uint32_t zero_first = 0, texels_first = 0, zero_rest = 0, texels_rest = 0;
    AlphaGrid grid{};   // when has_grid
};

}  // namespace jet2::gxm
