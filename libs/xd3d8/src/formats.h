#pragma once
// Per-format facts, copied from D3D's own table at 0x0019A058: one byte per format code 0x00-0x41 (Ghidra,
// default.xbe). Bits 2-5 are the bits per pixel, bit 6 marks depth/stencil formats, bit 7 renderable formats, bit 0
// swizzled and bit 1 linear layouts; the DXT formats have neither layout bit (notes §C, §2.3).
#include "xd3d8/d3d_types.h"

namespace xd3d8::detail {

struct FormatInfo {
    bool known = false;   // false for codes the table has 0 for, and for codes past its end
    DWORD bits_per_pixel = 0;
    bool swizzled = false;
    bool linear = false;
    bool depth = false;
    bool renderable = false;
};

FormatInfo format_info(DWORD code);

// The DXT codes: 0x0C DXT1 (4 bits per pixel), 0x0E DXT2/3 and 0x0F DXT4/5 (8 bits per pixel), stored in 4x4 blocks.
bool is_dxt(DWORD code);

}  // namespace xd3d8::detail
