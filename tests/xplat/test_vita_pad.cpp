#include <doctest/doctest.h>
#include "common/vita_pad.h"

using namespace xplat;

TEST_CASE("Vita pad: face buttons and shoulders use the Xbox analog buttons") {
    VitaPadReading reading;
    reading.buttons = VitaCross | VitaCircle | VitaSquare | VitaTriangle | VitaL | VitaR;
    const auto pad = vita_pad_state(reading);
    for (int button : {XPLAT_PAD_A, XPLAT_PAD_B, XPLAT_PAD_X, XPLAT_PAD_Y,
                       XPLAT_PAD_LEFT_TRIGGER, XPLAT_PAD_RIGHT_TRIGGER})
        CHECK(pad.analog[button] == 255);
    CHECK(pad.analog[XPLAT_PAD_WHITE] == 0);
    CHECK(pad.analog[XPLAT_PAD_BLACK] == 0);
}

TEST_CASE("Vita pad: digital buttons and centered sticks") {
    VitaPadReading reading;
    reading.buttons = VitaUp | VitaDown | VitaLeft | VitaRight | VitaStart | VitaSelect;
    const auto pad = vita_pad_state(reading);
    CHECK(pad.buttons == (XPLAT_PAD_DPAD_UP | XPLAT_PAD_DPAD_DOWN | XPLAT_PAD_DPAD_LEFT |
                          XPLAT_PAD_DPAD_RIGHT | XPLAT_PAD_START | XPLAT_PAD_BACK));
    CHECK(pad.thumb_lx == 0);
    CHECK(pad.thumb_ly == 0);
    CHECK(pad.thumb_rx == 0);
    CHECK(pad.thumb_ry == 0);
}

TEST_CASE("Vita pad: stick endpoints span the Xbox range with Y pointing up") {
    VitaPadReading reading;
    reading.lx = reading.ly = 0;
    reading.rx = reading.ry = 255;
    const auto pad = vita_pad_state(reading);
    CHECK(pad.thumb_lx == -32768);
    CHECK(pad.thumb_ly == 32767);
    CHECK(pad.thumb_rx == 32767);
    CHECK(pad.thumb_ry == -32768);
}

TEST_CASE("Vita pad: rear halves press White and Black and release without retained state") {
    VitaPadReading reading;
    reading.back_area = {100, 200, 2099, 1199};
    reading.back[0] = {1099, 200};
    reading.back[1] = {1100, 1199};
    reading.back_count = 2;
    auto pad = vita_pad_state(reading);
    CHECK(pad.analog[XPLAT_PAD_WHITE] == 255);
    CHECK(pad.analog[XPLAT_PAD_BLACK] == 255);
    reading.back_count = 0;
    pad = vita_pad_state(reading);
    CHECK(pad.analog[XPLAT_PAD_WHITE] == 0);
    CHECK(pad.analog[XPLAT_PAD_BLACK] == 0);
}

TEST_CASE("Vita pad: only the front panel's lower outer quarters press stick clicks") {
    VitaPadReading reading;
    reading.front_area = {100, 200, 2099, 1199};
    reading.front = {{{599, 950}, {1600, 1199}, {600, 950}, {1599, 950}, {100, 949}}};
    reading.front_count = 5;
    CHECK(vita_pad_state(reading).buttons == (XPLAT_PAD_LEFT_THUMB | XPLAT_PAD_RIGHT_THUMB));
    reading.front[0] = {600, 950};
    reading.front[1] = {1599, 1199};
    CHECK(vita_pad_state(reading).buttons == 0);
}

TEST_CASE("Vita pad: invalid panels and touches outside the active area are ignored") {
    VitaPadReading reading;
    reading.front_count = reading.back_count = 1;
    CHECK(vita_pad_state(reading).buttons == 0);
    CHECK(vita_pad_state(reading).analog[XPLAT_PAD_WHITE] == 0);
    reading.front_area = reading.back_area = {100, 200, 2099, 1199};
    reading.front[0] = {99, 1199};
    reading.back[0] = {2100, 200};
    CHECK(vita_pad_state(reading).buttons == 0);
    CHECK(vita_pad_state(reading).analog[XPLAT_PAD_BLACK] == 0);
}

TEST_CASE("Vita quit: the chord must stay held for two seconds, including when the clock starts at zero") {
    VitaQuitHold hold;
    constexpr uint16_t chord = XPLAT_PAD_START | XPLAT_PAD_BACK;
    CHECK_FALSE(hold.update(chord, 0));
    CHECK_FALSE(hold.update(chord, 1'999'999'999));
    CHECK(hold.update(chord, 2'000'000'000));
    CHECK_FALSE(hold.update(XPLAT_PAD_START, 2'000'000'001));
    CHECK_FALSE(hold.update(chord, 3'000'000'000));
    CHECK_FALSE(hold.update(chord, 4'999'999'999));
    CHECK(hold.update(chord, 5'000'000'000));
}

TEST_CASE("Vita quit: a backwards clock restarts the hold") {
    VitaQuitHold hold;
    constexpr uint16_t chord = XPLAT_PAD_START | XPLAT_PAD_BACK;
    CHECK_FALSE(hold.update(chord, 10'000'000'000));
    CHECK_FALSE(hold.update(chord, 9'000'000'000));
    CHECK_FALSE(hold.update(chord, 10'999'999'999));
    CHECK(hold.update(chord, 11'000'000'000));
}
