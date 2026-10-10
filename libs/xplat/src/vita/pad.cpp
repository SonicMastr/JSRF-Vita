// M15-D7: direct pad and both touch panels; SDK declarations in psp2/ctrl.h and psp2/touch.h.
#include "pad.h"

#include <SDL3/SDL_error.h>
#include <psp2/ctrl.h>
#include <psp2/touch.h>

#include <algorithm>

#include "common/vita_pad.h"

namespace xplat_vita {
namespace {

static_assert(uint32_t(SCE_CTRL_SELECT) == xplat::VitaSelect && uint32_t(SCE_CTRL_START) == xplat::VitaStart &&
              uint32_t(SCE_CTRL_UP) == xplat::VitaUp && uint32_t(SCE_CTRL_DOWN) == xplat::VitaDown &&
              uint32_t(SCE_CTRL_LEFT) == xplat::VitaLeft && uint32_t(SCE_CTRL_RIGHT) == xplat::VitaRight &&
              uint32_t(SCE_CTRL_CROSS) == xplat::VitaCross && uint32_t(SCE_CTRL_CIRCLE) == xplat::VitaCircle &&
              uint32_t(SCE_CTRL_SQUARE) == xplat::VitaSquare && uint32_t(SCE_CTRL_TRIANGLE) == xplat::VitaTriangle &&
              uint32_t(SCE_CTRL_LTRIGGER) == xplat::VitaL && uint32_t(SCE_CTRL_RTRIGGER) == xplat::VitaR);
static_assert(SCE_TOUCH_MAX_REPORT == 8);

bool g_started = false;
xplat::VitaPadReading g_reading;
xplat_pad_state g_pad{};

bool start_touch(unsigned port, xplat::VitaTouchArea& area) {
    SceTouchPanelInfo info{};
    int result = sceTouchGetPanelInfo(port, &info);
    if (result >= 0) result = sceTouchSetSamplingState(port, SCE_TOUCH_SAMPLING_STATE_START);
    if (result < 0) {
        SDL_SetError("Vita touch panel %u: error 0x%08X", port, unsigned(result));
        return false;
    }
    area = {info.minAaX, info.minAaY, info.maxAaX, info.maxAaY};
    return true;
}

size_t read_touch(unsigned port, std::array<xplat::VitaTouchPoint, 8>& points) {
    SceTouchData touch{};
    if (sceTouchPeek(port, &touch, 1) < 1) return 0;
    const size_t count = std::min(size_t(touch.reportNum), points.size());
    for (size_t i = 0; i < count; ++i) points[i] = {touch.report[i].x, touch.report[i].y};
    return count;
}

}  // namespace

bool init_pad() {
    if (g_started) return true;
    const int result = sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
    if (result < 0) {
        SDL_SetError("Vita controller: error 0x%08X", unsigned(result));
        return false;
    }
    if (!start_touch(SCE_TOUCH_PORT_FRONT, g_reading.front_area)) return false;
    if (!start_touch(SCE_TOUCH_PORT_BACK, g_reading.back_area)) {
        sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_STOP);
        return false;
    }
    g_started = true;
    poll_pad();
    return true;
}

void shutdown_pad() {
    if (!g_started) return;
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_STOP);
    sceTouchSetSamplingState(SCE_TOUCH_PORT_BACK, SCE_TOUCH_SAMPLING_STATE_STOP);
    g_started = false;
    g_reading = {};
    g_pad = {};
}

void poll_pad() {
    g_pad = {};
    if (!g_started) return;
    SceCtrlData control{};
    if (sceCtrlPeekBufferPositive(0, &control, 1) < 1) return;
    g_reading.buttons = control.buttons;
    g_reading.lx = control.lx;
    g_reading.ly = control.ly;
    g_reading.rx = control.rx;
    g_reading.ry = control.ry;
    g_reading.front_count = read_touch(SCE_TOUCH_PORT_FRONT, g_reading.front);
    g_reading.back_count = read_touch(SCE_TOUCH_PORT_BACK, g_reading.back);
    g_pad = xplat::vita_pad_state(g_reading);
}

xplat_pad_state pad_state() { return g_pad; }

}  // namespace xplat_vita
