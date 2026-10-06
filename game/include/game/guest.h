#pragma once
// Where the game code finds the XBE image (spec M7-D1). In jsrf.exe the loader maps the image at its own addresses
// (base 0x00010000), so a game global at address A is at A. Unit tests give the code a buffer standing in for the
// image instead, so they can run without the XBE.
#include <cstdint>

namespace game {

constexpr uint32_t kImageBase = 0x00010000;   // the XBE's base address (spec §4)

namespace detail {
extern uint8_t* g_image;   // set_image's argument
}  // namespace detail

// The image's first byte in this process: the image itself (jsrf.exe passes kImageBase), or a test buffer covering
// kImageBase onwards. nullptr until set.
void set_image(uint8_t* image);

// The game global at XBE address `address`.
template <typename T>
T& global(uint32_t address) {
    return *reinterpret_cast<T*>(detail::g_image + (address - kImageBase));
}

}  // namespace game
