// The game's language for the Vita's (host/player_language.h).
#include <doctest.h>

#include "../../host/player_language.h"

using jet2::game_language;

TEST_CASE("a European disc's languages are the game's numbers for them") {
    CHECK(game_language("fr") == 2);
    CHECK(game_language("de") == 3);
    CHECK(game_language("es") == 4);
    CHECK(game_language("it") == 5);
}

TEST_CASE("any other language is English") {
    CHECK(game_language("en") == 1);
    CHECK(game_language("ja") == 1);
    CHECK(game_language("nl") == 1);
    CHECK(game_language("") == 1);
    CHECK(game_language(nullptr) == 1);
}
