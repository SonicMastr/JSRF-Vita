// Prints the two groups of buttons that game/button_pictures.h draws, for test_button_files.py: for each group its
// place in the sheet as four numbers on a line, then its texels as bytes of red, green and blue.
#include "../../game/button_pictures.h"

#include <cstdio>
#include <initializer_list>

int main() {
    for (const jet2::ButtonBorder & border : jet2::BUTTON_BORDERS) {
        const jet2::Texels & place = border.place;
        std::printf("%d %d %d %d\n", place.x, place.y, place.width, place.height);
        for (int y = place.y; y < place.y + place.height; y++)
            for (int x = place.x; x < place.x + place.width; x++) {
                const jet2::Colour colour = jet2::painted(border, x, y, {0, 0, 0});
                for (int part : {colour.r, colour.g, colour.b}) std::putchar(part);
            }
    }
}
