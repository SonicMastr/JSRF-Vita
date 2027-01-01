// The game's language for a locale's: French, German, Spanish and Italian as a European disc has them, English for any
// other.
#pragma once

#include <string.h>

namespace jet2 {

constexpr int kEnglish = 1;   // the numbers of jsrf.ini's `language`

// language: two letters, as SDL_Locale has them (ISO 639-1)
inline int game_language(const char* language) {
    constexpr struct {
        const char* letters;
        int number;
    } kEuropean[] = {{"fr", 2}, {"de", 3}, {"es", 4}, {"it", 5}};
    for (const auto& one : kEuropean)
        if (language && strcmp(language, one.letters) == 0) return one.number;
    return kEnglish;
}

}  // namespace jet2
