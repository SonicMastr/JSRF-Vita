#include "vita_pad.h"

#include <algorithm>

namespace xplat {

namespace {

int16_t stick(uint8_t value, bool flip) {
    // SceCtrlData axes center on 128. Each half spans its full Xbox range despite having 128 and 127 steps (M15-D7).
    const int centered = int(value) - 128;
    if (flip) return int16_t(centered < 0 ? -centered * 32767 / 128 : -centered * 32768 / 127);
    return int16_t(centered < 0 ? centered * 32768 / 128 : centered * 32767 / 127);
}

bool inside(const VitaTouchArea& area, const VitaTouchPoint& point) {
    return area.max_x >= area.min_x && area.max_y >= area.min_y &&
           point.x >= area.min_x && point.x <= area.max_x && point.y >= area.min_y && point.y <= area.max_y;
}

}  // namespace

xplat_pad_state vita_pad_state(const VitaPadReading& reading) {
    xplat_pad_state pad{};
    const struct { uint32_t vita; uint16_t xbox; } digital[] = {
        {VitaUp, XPLAT_PAD_DPAD_UP}, {VitaDown, XPLAT_PAD_DPAD_DOWN},
        {VitaLeft, XPLAT_PAD_DPAD_LEFT}, {VitaRight, XPLAT_PAD_DPAD_RIGHT},
        {VitaStart, XPLAT_PAD_START}, {VitaSelect, XPLAT_PAD_BACK}
    };
    for (const auto& button : digital)
        if (reading.buttons & button.vita) pad.buttons |= button.xbox;
    const struct { uint32_t vita; int xbox; } analog[] = {
        {VitaCross, XPLAT_PAD_A}, {VitaCircle, XPLAT_PAD_B},
        {VitaSquare, XPLAT_PAD_X}, {VitaTriangle, XPLAT_PAD_Y},
        {VitaL, XPLAT_PAD_LEFT_TRIGGER}, {VitaR, XPLAT_PAD_RIGHT_TRIGGER}
    };
    for (const auto& button : analog)
        if (reading.buttons & button.vita) pad.analog[button.xbox] = 255;
    pad.thumb_lx = stick(reading.lx, false);
    pad.thumb_ly = stick(reading.ly, true);
    pad.thumb_rx = stick(reading.rx, false);
    pad.thumb_ry = stick(reading.ry, true);
    for (size_t i = 0; i < std::min(reading.back_count, reading.back.size()); ++i) {
        const auto& point = reading.back[i];
        const auto& area = reading.back_area;
        if (!inside(area, point)) continue;
        const int width = area.max_x - area.min_x + 1;
        pad.analog[(point.x - area.min_x) * 2 < width ? XPLAT_PAD_WHITE : XPLAT_PAD_BLACK] = 255;
    }
    for (size_t i = 0; i < std::min(reading.front_count, reading.front.size()); ++i) {
        const auto& point = reading.front[i];
        const auto& area = reading.front_area;
        if (!inside(area, point)) continue;
        // The lower outer quarter of the active area is each click region (M15-D7); SDK maxima are inclusive.
        const int width = area.max_x - area.min_x + 1;
        const int height = area.max_y - area.min_y + 1;
        if ((point.y - area.min_y) * 4 < height * 3) continue;
        if ((point.x - area.min_x) * 4 < width) pad.buttons |= XPLAT_PAD_LEFT_THUMB;
        if ((point.x - area.min_x) * 4 >= width * 3) pad.buttons |= XPLAT_PAD_RIGHT_THUMB;
    }
    return pad;
}

bool VitaQuitHold::update(uint16_t xbox_buttons, uint64_t now_ns) {
    constexpr uint16_t chord = XPLAT_PAD_START | XPLAT_PAD_BACK;
    if ((xbox_buttons & chord) != chord) {
        held_ = false;
        return false;
    }
    if (!held_ || now_ns < start_ns_) {
        held_ = true;
        start_ns_ = now_ns;
    }
    return now_ns - start_ns_ >= 2'000'000'000;
}

}  // namespace xplat
