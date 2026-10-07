// The folded setters found next to the light (game/src/common/dword_setters.cpp).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "common/dword_setters.h"

TEST_CASE("text: the folded setters write one dword at +0x44 or +0x48 and nothing else") {
    uint8_t object[0x50];
    std::memset(object, 0xA5, sizeof object);
    game::common::set_dword_at_44(object, 0x11223344);
    game::common::set_dword_at_48(object, 0x55667788);
    uint32_t at44, at48, at40, at4c;
    std::memcpy(&at44, object + 0x44, 4);
    std::memcpy(&at48, object + 0x48, 4);
    std::memcpy(&at40, object + 0x40, 4);
    std::memcpy(&at4c, object + 0x4C, 4);
    CHECK(at44 == 0x11223344);
    CHECK(at48 == 0x55667788);
    CHECK(at40 == 0xA5A5A5A5);
    CHECK(at4c == 0xA5A5A5A5);
}
