#include "present_vita.h"

#include <psp2/display.h>

#include "errors.h"
#include "gxm_calls.h"
#include "present.h"

namespace jet2::gxm {

void flip_display(const void* data) {
    const DisplayEntry& entry = *static_cast<const DisplayEntry*>(data);
    const uint64_t started_us = calls::now_us();
    SceDisplayFrameBuf frame{};
    frame.size = sizeof frame;
    frame.base = entry.pixels;
    frame.pitch = kDisplayWidth;   // pixels
    frame.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    frame.width = kDisplayWidth;
    frame.height = kDisplayHeight;
    // At the next vertical blank, whatever Jet2's vsync option says, and the callback blocks until the flip is done so
    // that the old buffer is free when it returns (Graphics guide 7.2). The immediate timing is refused when the set
    // changes geometry or format, as the first one after start-up does (SCE_DISPLAY_ERROR_INVALID_UPDATETIMING,
    // Internals Guide; on the devkit every flip failed with it).
    note_result("sceDisplaySetFrameBuf", sceDisplaySetFrameBuf(&frame, SCE_DISPLAY_SETBUF_NEXTFRAME));
    note_result("sceDisplayWaitSetFrameBuf", sceDisplayWaitSetFrameBuf());
    const uint64_t done_us = calls::now_us();
    FlipTimes& times = flip_times();
    times.flips.fetch_add(1);
    times.callback_us.fetch_add(static_cast<uint32_t>(done_us - started_us));
    times.queued_us.fetch_add(static_cast<uint32_t>(done_us - entry.queued_us));
}

}  // namespace jet2::gxm
