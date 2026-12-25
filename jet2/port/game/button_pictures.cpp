// The HUD's sprite sheet with the Vita's buttons (button_pictures.h), where game/menu_patches.py has the game call it:
// before a texture of a file is loaded.
#include "button_pictures.h"

void jet2_button_pictures(unsigned key, unsigned size, unsigned flags, void * texels) {
    jet2::draw_vita_buttons(key, size, flags, (uint8_t *)texels);
}
