#pragma once
// Pure Vita input mapping (M15-D7); button bits come from VitaSDK psp2common/ctrl.h.
#include <array>
#include <cstddef>
#include <cstdint>

#include "xplat/xplat.h"

namespace xplat {

enum VitaButton : uint32_t {
    VitaSelect = 0x0001, VitaStart = 0x0008,
    VitaUp = 0x0010, VitaRight = 0x0020, VitaDown = 0x0040, VitaLeft = 0x0080,
    VitaL = 0x0100, VitaR = 0x0200,
    VitaTriangle = 0x1000, VitaCircle = 0x2000, VitaCross = 0x4000, VitaSquare = 0x8000
};

struct VitaTouchPoint { int x = 0, y = 0; };
struct VitaTouchArea { int min_x = 0, min_y = 0, max_x = -1, max_y = -1; };
struct VitaPadReading {
    uint32_t buttons = 0;
    uint8_t lx = 128, ly = 128, rx = 128, ry = 128;
    VitaTouchArea front_area, back_area;
    std::array<VitaTouchPoint, 8> front{}, back{};   // SCE_TOUCH_MAX_REPORT in psp2/touch.h
    size_t front_count = 0, back_count = 0;
};

xplat_pad_state vita_pad_state(const VitaPadReading& reading);

// Start+Select must stay held for two host seconds (M15-D9), independent of the guest's virtual clock.
class VitaQuitHold {
public:
    bool update(uint16_t xbox_buttons, uint64_t now_ns);
private:
    bool held_ = false;
    uint64_t start_ns_ = 0;
};

}  // namespace xplat
