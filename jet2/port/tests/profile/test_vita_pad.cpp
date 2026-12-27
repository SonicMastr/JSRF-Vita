// jet2/port/input/vita_pad.h against what Jet2 read through SDL for the same bytes: SDL's Vita joystick driver
// (SDL_sysjoystick.c, SDL 3.4.16, zlib licence; transcribed below), SDL's mapping of "PSVita Controller"
// (SDL_gamepad_db.h), SDL_GetGamepadAxis's scaling (SDL_gamepad.c) and pads.cpp's ReadPad.
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "vita_pad.h"

namespace {

struct Point { int x, y; };

void lerp(Point * dest, const Point * first, const Point * second, float t) {
    dest->x = first->x + (int)((second->x - first->x) * t);
    dest->y = first->y + (int)((second->y - first->y) * t);
}

int sdl_bezier_y(float t) {
    static Point a = { 0, 0 }, b = { 0, 0 }, c = { 128, 32767 }, d = { 128, 32767 };
    Point ab, bc, cd, abbc, bccd, dest;
    lerp(&ab, &a, &b, t);
    lerp(&bc, &b, &c, t);
    lerp(&cd, &c, &d, t);
    lerp(&abbc, &ab, &bc, t);
    lerp(&bccd, &bc, &cd, t);
    lerp(&dest, &abbc, &bccd, t);
    return dest.y;
}

int sdl_analog_map(int raw) {
    static int map[256];
    for (int i = 0; i < 128; i++) {
        float t = (float)i / 127.0f;
        map[i + 128] = sdl_bezier_y(t);
        map[127 - i] = -1 * map[i + 128];
    }
    return map[raw];
}

// A joystick axis -32768..32767 as the gamepad's trigger 0..32767, then pads.cpp's byte.
int sdl_trigger_byte(int raw) {
    int value = sdl_analog_map(raw);
    float normalized = (float)(value - (-32768)) / (32767 - (-32768));
    value = 0 + (int)(normalized * (32767 - 0));
    return value <= 0 ? 0 : value * 255 / 32767;
}

vitapad::Sample at_rest() {
    return { 0, 128, 128, 128, 128, 0, 0 };
}

}  // namespace

TEST_CASE("the sticks give what SDL's Vita driver gave, for every byte") {
    for (int raw = 0; raw < 256; raw++) {
        CAPTURE(raw);
        vitapad::Sample s = at_rest();
        s.lx = s.ly = s.rx = s.ry = (uint8_t)raw;
        pads::State p = vitapad::state(s);
        const int x = sdl_analog_map(raw);
        const int up = -x > 32767 ? 32767 : -x;
        CHECK(p.lx == x);
        CHECK(p.rx == x);
        CHECK(p.ly == up);
        CHECK(p.ry == up);
    }
}

TEST_CASE("the triggers give what SDL gave, and count as down past a third") {
    for (int raw = 0; raw < 256; raw++) {
        CAPTURE(raw);
        vitapad::Sample s = at_rest();
        s.lt = (uint8_t)raw;
        pads::State p = vitapad::state(s);
        CHECK(p.lt == sdl_trigger_byte(raw));
        CHECK(p.rt == 0);
        CHECK(((p.buttons & 1 << pads::LT) != 0) == (sdl_trigger_byte(raw) > 85));
        CHECK((p.buttons & 1 << pads::RT) == 0);
        s.lt = 0;
        s.rt = (uint8_t)raw;
        p = vitapad::state(s);
        CHECK(p.rt == sdl_trigger_byte(raw));
        CHECK(((p.buttons & 1 << pads::RT) != 0) == (sdl_trigger_byte(raw) > 85));
    }
}

TEST_CASE("L and R are the Xbox pad's triggers, pulled all the way") {
    // SCE_CTRL_L1 and SCE_CTRL_R1 (psp2common/ctrl.h), which are the Vita's L and R in the "2" functions
    vitapad::Sample s = at_rest();
    s.buttons = 0x0400;
    pads::State p = vitapad::state(s);
    CHECK(p.lt == 255);
    CHECK(p.rt == 0);
    CHECK(p.buttons == 1 << pads::LT);   // and not White, Jet2's free camera

    s.buttons = 0x0800;
    p = vitapad::state(s);
    CHECK(p.lt == 0);
    CHECK(p.rt == 255);
    CHECK(p.buttons == 1 << pads::RT);   // and not Black, Jet2's hidden HUD

    // both at once, and L beside a half pulled L2 (a wireless controller on PlayStation TV)
    s.buttons = 0x0400 | 0x0800;
    s.lt = 128;
    p = vitapad::state(s);
    CHECK(p.lt == 255);
    CHECK(p.rt == 255);
}

TEST_CASE("each other button is the one SDL's mapping gave") {
    // SCE_CTRL_ values (psp2common/ctrl.h) against SDL's "PSVita Controller" mapping and pads.cpp's table
    const struct { uint32_t sce; int button; } expected[] = {
        { 0x4000, pads::A },     // cross: a:b2
        { 0x2000, pads::B },     // circle: b:b1
        { 0x8000, pads::X },     // square: x:b3
        { 0x1000, pads::Y },     // triangle: y:b0
        { 0x0001, pads::BACK },  // select
        { 0x0008, pads::START },
        { 0x0002, pads::L3 },
        { 0x0004, pads::R3 },
        { 0x0010, pads::UP },
        { 0x0040, pads::DOWN },
        { 0x0080, pads::LEFT },
        { 0x0020, pads::RIGHT },
    };
    for (const auto & e : expected) {
        CAPTURE(e.sce);
        vitapad::Sample s = at_rest();
        s.buttons = e.sce;
        CHECK(vitapad::state(s).buttons == 1 << e.button);
    }
}

TEST_CASE("the rear touchpad's halves are the sticks pressed in") {
    const int middle = 960;   // of 0 to 1919
    const int16_t left[] = { 0 }, left_edge[] = { 959 }, right_edge[] = { 960 }, right[] = { 1919 };
    CHECK(vitapad::rear_buttons(left, 0, middle) == 0);   // no finger
    CHECK(vitapad::rear_buttons(left, 1, middle) == 0x0002);
    CHECK(vitapad::rear_buttons(left_edge, 1, middle) == 0x0002);
    CHECK(vitapad::rear_buttons(right_edge, 1, middle) == 0x0004);
    CHECK(vitapad::rear_buttons(right, 1, middle) == 0x0004);
    // a finger of each hand, and two of one
    const int16_t both[] = { 1500, 300 }, two[] = { 100, 800 };
    CHECK(vitapad::rear_buttons(both, 2, middle) == 0x0006);
    CHECK(vitapad::rear_buttons(two, 2, middle) == 0x0002);

    // beside the buttons that are held
    vitapad::Sample s = at_rest();
    s.buttons = 0x4000 | vitapad::rear_buttons(both, 2, middle);
    CHECK(vitapad::state(s).buttons == (1 << pads::A | 1 << pads::L3 | 1 << pads::R3));
}

TEST_CASE("L2 and R2's button bits, the PS button and the volume keys press nothing") {
    vitapad::Sample s = at_rest();
    s.buttons = 0x0100 | 0x0200 | 0x10000 | 0x100000 | 0x200000;
    const pads::State p = vitapad::state(s);
    CHECK(p.buttons == 0);
    CHECK(p.connected);
    CHECK(p.lx == 0);
    CHECK(p.ly == 0);
    CHECK(p.lt == 0);
}
