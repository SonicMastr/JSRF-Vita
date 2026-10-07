// The text printer's colour codes (game/src/text/text.h): "$c<digit>" in a text sets the current layer's colour.
#include "text/printer_memory.h"
#include "text/text.h"

namespace game::text {
namespace {

// The eight colours of the jump table at 0x0003C9E0, by code: black, white, red, green, blue, yellow, magenta, cyan.
constexpr uint32_t kColours[8] = {0x000000, 0xFFFFFF, 0xFF0000, 0x00FF00, 0x0000FF, 0xFFFF00, 0xFF00FF, 0x00FFFF};
constexpr uint32_t kOtherColour = 0xFFFFFF;   // a code above 7 (CMP EAX,7; JA, unsigned): white

}  // namespace

// 0x0003C8D0 (thiscall, RET 4): colour[layer] = alpha[layer] << 24 | the code's colour. The layer is read once. Its
// callers (0x0003CFD5) ignore EAX, which is left holding the layer.
void set_colour(TextPrinter* self, uint32_t colour_code) {
    const uint32_t rgb = colour_code < 8 ? kColours[colour_code] : kOtherColour;
    const uint32_t layer = self->layer;
    detail::colour_of(self, layer) = (detail::alpha_of(self, layer) << 24) | rgb;
}

}  // namespace game::text
