// A picture of the display buffer as a BMP file.
#pragma once

#include <cstdint>

namespace jet2::gxm {

// rgba: `height` rows of `width` R,G,B,A pixels, `stride` bytes apart (the display's A8B8G8R8), top row first.
// Writes a 32-bit top-down BMP.
bool write_bmp(const char* path, const uint8_t* rgba, uint32_t width, uint32_t height, uint32_t stride);

}  // namespace jet2::gxm
