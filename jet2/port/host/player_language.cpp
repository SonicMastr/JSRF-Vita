// The language set in the Vita's settings, for a European disc when jsrf.ini names none (build/edits.py, window.cpp).
#include "player_language.h"

#include <SDL3/SDL.h>

extern "C" int jet2_player_language(void) {
    int count = 0;
    SDL_Locale** const locales = SDL_GetPreferredLocales(&count);
    const int language = jet2::game_language(locales && count > 0 ? locales[0]->language : nullptr);
    SDL_free(locales);
    return language;
}
