#include "game/guest.h"

namespace game {

uint8_t* detail::g_image = nullptr;

void set_image(uint8_t* image) {
    detail::g_image = image;
}

}  // namespace game
